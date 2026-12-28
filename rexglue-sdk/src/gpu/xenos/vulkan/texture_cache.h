/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2022 Ben Vanik. All rights reserved.                             *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 *
 * @modified    Tom Clay, 2026 - Adapted for ReXGlue runtime
 */

#pragma once

#include <array>
#include <memory>
#include <unordered_map>
#include <utility>
#include <vector>

#include "gpu/xenos/pipeline/texture/cache.h"
#include "gpu/xenos/host/vulkan/scaled_resolve_segments.h"
#include "gpu/xenos/vulkan/shader.h"
#include "gpu/xenos/vulkan/shared_memory.h"
#include <rex/hash.h>
#include "gpu/xenos/host/vulkan/vulkan_mem_alloc.h"
#include "gpu/xenos/host/vulkan/vulkan_upload_buffer_pool.h"

namespace rex::gpu::vulkan {

class VulkanCommandProcessor;

class VulkanTextureCache final : public TextureCache {
  struct Key {};

 public:
  explicit VulkanTextureCache(Key, const xenos::RegisterFile& register_file,
                              const XenosSettings& settings, VulkanSharedMemory& shared_memory,
                              u32 draw_resolution_scale_x, u32 draw_resolution_scale_y,
                              VulkanCommandProcessor& command_processor,
                              VkPipelineStageFlags guest_shader_pipeline_stages);

  union SamplerParameters {
    u32 value;
    struct {
      xenos::ClampMode clamp_x : 3;
      xenos::ClampMode clamp_y : 3;
      xenos::ClampMode clamp_z : 3;
      xenos::BorderColor border_color : 2;
      u32 mag_linear : 1;
      u32 min_linear : 1;
      u32 mip_linear : 1;
      xenos::AnisoFilter aniso_filter : 3;
      u32 mip_min_level : 4;
      u32 mip_base_map : 1; /**< True when fetching is limited to mip_min_level. */
    };

    SamplerParameters() : value(0) { REX_STATIC_ASSERT_SIZE(*this, sizeof(value)); }
    struct Hasher {
      size_t operator()(const SamplerParameters& parameters) const {
        return std::hash<u32>{}(parameters.value);
      }
    };
    bool operator==(const SamplerParameters& parameters) const { return value == parameters.value; }
    bool operator!=(const SamplerParameters& parameters) const { return value != parameters.value; }
  };

  static std::unique_ptr<VulkanTextureCache> Create(
      const xenos::RegisterFile& register_file, const XenosSettings& settings,
      VulkanSharedMemory& shared_memory, u32 draw_resolution_scale_x, u32 draw_resolution_scale_y,
      VulkanCommandProcessor& command_processor,
      VkPipelineStageFlags guest_shader_pipeline_stages) {
    auto texture_cache = std::make_unique<VulkanTextureCache>(
        Key{}, register_file, settings, shared_memory, draw_resolution_scale_x,
        draw_resolution_scale_y, command_processor, guest_shader_pipeline_stages);
    if (!texture_cache->Initialize()) {
      return nullptr;
    }
    return texture_cache;
  }

  ~VulkanTextureCache();

  class ResolveWriteThroughTexture {
   public:
    VkDescriptorSet GetStorageDescriptor() const { return storage_descriptor_; }
    u32 GetWidth() const { return width_; }
    u32 GetHeight() const { return height_; }
    bool IsGuestWriteDeferred() const { return guest_write_deferred_; }

   private:
    friend class VulkanTextureCache;
    Texture* texture_ = nullptr;
    VkDescriptorSet storage_descriptor_ = VK_NULL_HANDLE;
    u32 width_ = 0;
    u32 height_ = 0;
    bool guest_write_deferred_ = false;
  };

  void SetResolveWriteThroughAvailable(bool available) {
    resolve_write_through_available_ = available && direct_rgba8_unorm_storage_;
    if (resolve_write_through_available_) EnableResolveWriteThrough();
  }
  ResolveWriteThroughTexture PrepareResolveWriteThrough(const draw_state::ResolveRequest& resolve);
  bool PrepareScaledResolveWrite(u64 start, u64 length, u32 pitch_tiles, u32 resolve_flags,
                                 ResolveWriteThroughTexture& refreshed);
  void BeginResolveWriteThrough(const ResolveWriteThroughTexture& refreshed);
  void FinishResolveWriteThrough(u32 start, u32 length,
                                 const ResolveWriteThroughTexture& refreshed) {
    TextureCache::MarkRangeAsResolved(start, length, refreshed.texture_);
  }

  void ClearCache() override;

  void BeginSubmission(u64 new_submission_index) override;
  void BeginFrame() override;
  void EndFrame();

  /**
   * Creates and untiles the textures shaders need and enqueues their transition to the sampled
   * usage. Runs within a frame and may bind compute pipelines.
   *
   * @param used_texture_mask Mask of used fetch constants.
   */
  void RequestTextures(u32 used_texture_mask) override;

  VkImageView GetActiveBindingOrNullImageView(u32 fetch_constant_index,
                                              xenos::FetchOpDimension dimension, bool is_signed);
#if REX_PLATFORM_ANDROID
  // Called after RequestTextures, while the translated shader bindings are current.
  // Ordinary 2D bindings must be unsigned; the audited mixed shader may retain
  // its separate cube fetch on the original generic sampling path.
  bool HasValidUnsigned2DPixelBindings(const SPIRVShader& shader) const;
#endif

  SamplerParameters GetSamplerParameters(const VulkanShader::SamplerBinding& binding) const;

  /**
   * Returns the sampler and updates its last usage submission index, or VK_NULL_HANDLE on overflow
   * or on failure to create it. Needs an open submission and must run once per submission for every
   * used sampler.
   *
   * @param parameters Sampler configuration to look up or create.
   * @param has_overflown_out Receives true on a sampler overflow in a pending submission.
   */
  VkSampler UseSampler(SamplerParameters parameters, bool& has_overflown_out);
  /**
   * Returns the submission index to await so samplers can be freed after an overflow. It may be
   * the current submission, which then must be ended and a new one started.
   */
  u64 GetSubmissionToAwaitOnSamplerOverflow(u32 overflowed_sampler_count) const;

  /**
   * Returns the 2D view of the front buffer texture for fragment shader reading, or VK_NULL_HANDLE
   * on failure. The red and blue swap flag is set for a guest to host swizzle that swaps red and
   * blue, which devices without imageViewFormatSwizzle need in the presentation fallback.
   *
   * @param width_scaled_out Receives the scaled width.
   * @param height_scaled_out Receives the scaled height.
   * @param format_out Receives the texture format.
   * @param width_unscaled_out Receives the unscaled width when not null.
   * @param height_unscaled_out Receives the unscaled height when not null.
   * @param swap_source_needs_rb_swap_out Receives whether red and blue are swapped, when not null.
   */
  VkImageView RequestSwapTexture(u32& width_scaled_out, u32& height_scaled_out,
                                 xenos::TextureFormat& format_out,
                                 u32* width_unscaled_out = nullptr,
                                 u32* height_unscaled_out = nullptr,
                                 bool* swap_source_needs_rb_swap_out = nullptr);

  bool GetScaledResolveRange(u32 start_unscaled, u32 length_unscaled,
                             u32 length_scaled_alignment_log2, u64& start_scaled_out,
                             u64& length_scaled_out) const;
  bool CommitScaledResolveRange(u32 start_unscaled, u32 length_unscaled,
                                u32 length_scaled_alignment_log2 = 0) {
    return CommitScaledResolveMemory(start_unscaled, length_unscaled, length_scaled_alignment_log2);
  }
  bool GetScaledResolveBinding(u64 start_scaled, u64 length_scaled,
                               VkDescriptorBufferInfo& binding_out) const;
  bool GetScaledResolveBindingForRead(u64 start_scaled, u64 length_scaled,
                                      VkDescriptorBufferInfo& binding_out);
  bool HasDeferredScaledResolves() const { return deferred_scaled_resolve_count_ != 0; }
  bool MaterializeAllDeferredScaledResolves();
  void UseScaledResolveBufferForRead();
  void UseScaledResolveBufferForWrite(u64 written_start_scaled, u64 written_length_scaled);

 protected:
  bool IsSignedVersionSeparateForFormat(TextureKey key) const override;
  bool IsScaledResolveSupportedForFormat(TextureKey key) const override;
  u32 GetHostFormatSwizzle(TextureKey key) const override;

  u32 GetMaxHostTextureWidthHeight(xenos::DataDimension dimension) const override;
  u32 GetMaxHostTextureDepthOrArraySize(xenos::DataDimension dimension) const override;

  std::unique_ptr<Texture> CreateTexture(TextureKey key) override;

  bool CommitScaledResolveMemory(u32 start_unscaled, u32 length_unscaled,
                                 u32 length_scaled_alignment_log2 = 0) override;

  /**
   * When the packed mip tail is level 0, the loop counter counts the base tail and the mips tail
   * instead of the stored level.
   *
   * @return True when the load was queued.
   */
  bool LoadHostTextureDataFromResidentMemory(Texture& texture, bool load_base,
                                             bool load_mips) override;

  void UpdateHostTextureBindings(u32 fetch_constant_mask) override;

 private:
  enum LoadDescriptorSetIndex : u8 {
    kLoadDescriptorSetIndexDestination,
    kLoadDescriptorSetIndexSource,
    kLoadDescriptorSetCount,
  };

  struct HostFormat {
    LoadShaderIndex load_shader;
    VkFormat format = VK_FORMAT_UNDEFINED; /**< No integer formats, which are not filterable. */
    bool block_compressed = false; /**< True when kept compressed with the guest block size. */

    bool linear_filterable = false;
  };

  struct HostFormatPair {
    HostFormat format_unsigned;
    HostFormat format_signed;
    u32 swizzle = 0; /**< Maps Xenos swizzle components to Vulkan format components. */
    bool unsigned_signed_compatible = false;
  };

  class VulkanTexture final : public Texture {
   public:
    enum class Usage : u8 {
      kUndefined,
      kTransferDestination,
      kComputeDestination,
      kComputeSource,
      kGuestShaderSampled,
      kSwapSampled,
    };

    /**
     * Takes ownership of the image and its memory.
     *
     * @param texture_cache Texture cache supplying the allocator and command processor.
     * @param image Image destroyed with the texture.
     * @param allocation Allocation backing the image.
     * @param track_usage Whether usage transitions are tracked.
     */
    explicit VulkanTexture(VulkanTextureCache& texture_cache, const TextureKey& key, VkImage image,
                           VmaAllocation allocation, bool track_usage = true,
                           VkImageView storage_view = VK_NULL_HANDLE);
    ~VulkanTexture();

    VkImage GetImage() const { return image_; }
    VkImageView GetStorageView() const { return storage_view_; }

    /**
     * Sets the usage without a transition, the caller inserts the barrier.
     *
     * @return The previous usage.
     */
    Usage SetUsage(Usage new_usage) {
      Usage old_usage = usage_;
      usage_ = new_usage;
      return old_usage;
    }

    VkImageView GetView(bool is_signed, u32 host_swizzle, bool is_array = true);
    VkImageView GetOrCreate3DAs2DImageView(bool is_signed, u32 host_swizzle);

   private:
    union ViewKey {
      u32 key;
      struct {
        u32 is_signed_separate_view : 1;
        u32 host_swizzle : 12;
        u32 is_array : 1;
      };

      ViewKey() : key(0) { REX_STATIC_ASSERT_SIZE(*this, sizeof(key)); }

      using Hasher = rex::KeyHasher<ViewKey>;
      bool operator==(const ViewKey& other_key) const { return key == other_key.key; }
      bool operator!=(const ViewKey& other_key) const { return !(*this == other_key); }
    };

    static constexpr VkComponentSwizzle GetComponentSwizzle(u32 texture_swizzle,
                                                            u32 component_index) {
      xenos::TextureSwizzle texture_component_swizzle =
          static_cast<xenos::TextureSwizzle>((texture_swizzle >> (3 * component_index)) & 0b111);
      if (texture_component_swizzle == static_cast<xenos::TextureSwizzle>(component_index)) {
        // The portability subset requires IDENTITY here, not R, G, B, A.
        return VK_COMPONENT_SWIZZLE_IDENTITY;
      }
      switch (texture_component_swizzle) {
        case xenos::REXGPU_SWIZZLE_R:
          return VK_COMPONENT_SWIZZLE_R;
        case xenos::REXGPU_SWIZZLE_G:
          return VK_COMPONENT_SWIZZLE_G;
        case xenos::REXGPU_SWIZZLE_B:
          return VK_COMPONENT_SWIZZLE_B;
        case xenos::REXGPU_SWIZZLE_A:
          return VK_COMPONENT_SWIZZLE_A;
        case xenos::REXGPU_SWIZZLE_0:
          return VK_COMPONENT_SWIZZLE_ZERO;
        case xenos::REXGPU_SWIZZLE_1:
          return VK_COMPONENT_SWIZZLE_ONE;
        default:
          return VK_COMPONENT_SWIZZLE_IDENTITY;
      }
    }

    VkImage image_;
    VmaAllocation allocation_;
    VkImageView storage_view_;

    Usage usage_ = Usage::kUndefined;

    std::unordered_map<ViewKey, VkImageView, ViewKey::Hasher> views_;
    std::unique_ptr<VulkanTexture> texture_3d_as_2d_;
    VkImageView image_view_3d_as_2d_unsigned_ = VK_NULL_HANDLE;
    VkImageView image_view_3d_as_2d_signed_ = VK_NULL_HANDLE;
  };

  struct VulkanTextureBinding {
    VkImageView image_view_unsigned;
    VkImageView image_view_signed;

    VulkanTextureBinding() { Reset(); }

    void Reset() {
      image_view_unsigned = VK_NULL_HANDLE;
      image_view_signed = VK_NULL_HANDLE;
    }
  };

  struct Sampler {
    VkSampler sampler;
    bool uses_custom_border_color;
    u64 last_usage_submission;
    std::pair<const SamplerParameters, Sampler>* used_previous;
    std::pair<const SamplerParameters, Sampler>* used_next;
  };

  static constexpr bool AreDimensionsCompatible(xenos::FetchOpDimension binding_dimension,
                                                xenos::DataDimension resource_dimension) {
    switch (binding_dimension) {
      case xenos::FetchOpDimension::k1D:
      case xenos::FetchOpDimension::k2D:
        return resource_dimension == xenos::DataDimension::k1D ||
               resource_dimension == xenos::DataDimension::k2DOrStacked ||
               resource_dimension == xenos::DataDimension::k3D;
      case xenos::FetchOpDimension::k3DOrStacked:
        return resource_dimension == xenos::DataDimension::k3D;
      case xenos::FetchOpDimension::kCube:
        return resource_dimension == xenos::DataDimension::kCube;
      default:
        return false;
    }
  }

  /**
   * Creates the host formats, load pipelines, null images and sampler limit. Takes every sampler
   * allocation slot of the VkDevice except 16 kept for the overlay and the UI samplers.
   */
  bool Initialize();
  bool InitializeScaledResolveBuffer();
  void ShutdownScaledResolveBuffer();

  const HostFormatPair& GetHostFormatPair(TextureKey key) const;

  void GetTextureUsageMasks(VulkanTexture::Usage usage, VkPipelineStageFlags& stage_mask,
                            VkAccessFlags& access_mask, VkImageLayout& layout) const;
  bool AllocateScaledResolveBuffer(u64 start_scaled, u64 length_scaled);
  void GetScaledResolveUsageMasks(VkPipelineStageFlags& stage_mask_out,
                                  VkAccessFlags& access_mask_out, bool write) const;

  xenos::ClampMode NormalizeClampMode(xenos::ClampMode clamp_mode) const;

  VulkanCommandProcessor& command_processor_;
  VkPipelineStageFlags guest_shader_pipeline_stages_;

  // VMA suballocates because some drivers limit allocations to 4096.
  VmaAllocator vma_allocator_ = VK_NULL_HANDLE;

  static const HostFormatPair kBestHostFormats[64];
  static const HostFormatPair kHostFormatGBGRUnaligned;
  static const HostFormatPair kHostFormatBGRGUnaligned;
  static const HostFormatPair kHostFormatDXT1Unaligned;
  static const HostFormatPair kHostFormatDXT23Unaligned;
  static const HostFormatPair kHostFormatDXT45Unaligned;
  static const HostFormatPair kHostFormatDXNUnaligned;
  static const HostFormatPair kHostFormatDXT5AUnaligned;
  HostFormatPair host_formats_[64];

  // Converted guest data must stay alive until its texture-load submission completes.
  struct ConversionBuffer {
    VkBuffer buffer;
    VmaAllocation allocation;
    VkDeviceSize size;
    u64 submission;
  };
  std::vector<ConversionBuffer> conversion_buffers_;
  std::unique_ptr<gpu::vulkan::VulkanUploadBufferPool> override_upload_pool_;
  u8 conversion_reported_[64] = {};
  VkPipeline conversion_pipeline_ = VK_NULL_HANDLE;
  bool ConvertTextureRange(u32 guest_address, u32 size, TextureKey key,
                           VkDescriptorBufferInfo& source);

  static bool CanLoadDirectRGBA8(TextureKey key);
  bool LoadDirectRGBA8(VulkanTexture& texture);
  void UseRGBA8StorageImageForWrite(VulkanTexture& texture);
  struct DeferredScaledResolve {
    VulkanTexture* texture = nullptr;
    u64 start = 0;
    u64 length = 0;
    u32 width = 0;
    u32 height = 0;
    u32 pitch_tiles = 0;
    u32 endian_flags = 0;
  };
  bool MaterializeDeferredScaledResolves(u64 start, u64 length,
                                         const DeferredScaledResolve* superseded = nullptr);
  bool MaterializeDeferredScaledResolve(DeferredScaledResolve& resolve);
  void InitializeDeferredResolveMaterializer();
  VkPipelineLayout deferred_resolve_pipeline_layout_ = VK_NULL_HANDLE;
  VkPipeline deferred_resolve_pipeline_ = VK_NULL_HANDLE;
  std::array<DeferredScaledResolve, 4> deferred_scaled_resolves_ = {};
  u32 deferred_scaled_resolve_count_ = 0;
  u64 deferred_resolve_writes_ = 0;
  u64 materialized_resolve_writes_ = 0;
  u64 superseded_resolve_bytes_ = 0;
  VkPipelineLayout direct_rgba8_load_pipeline_layout_ = VK_NULL_HANDLE;
  std::array<VkPipeline, 2> direct_rgba8_load_pipelines_ = {};
  bool direct_rgba8_unorm_storage_ = false;
  bool direct_rgba8_snorm_storage_ = false;
  bool resolve_write_through_available_ = false;
  u64 direct_rgba8_load_count_ = 0;
  u64 direct_rgba8_load_pixels_ = 0;
  VkPipelineLayout load_pipeline_layout_ = VK_NULL_HANDLE;
  std::array<VkPipeline, kLoadShaderCount> load_pipelines_{};
  std::array<VkPipeline, kLoadShaderCount> load_pipelines_scaled_{};

  std::array<VkDeviceMemory, 2> null_images_memory_{};
  VkImage null_image_2d_array_cube_ = VK_NULL_HANDLE;
  VkImage null_image_3d_ = VK_NULL_HANDLE;
  VkImageView null_image_view_2d_array_ = VK_NULL_HANDLE;
  VkImageView null_image_view_cube_ = VK_NULL_HANDLE;
  VkImageView null_image_view_3d_ = VK_NULL_HANDLE;
  bool null_images_cleared_ = false;

  std::array<VulkanTextureBinding, xenos::kTextureFetchConstantCount> vulkan_texture_bindings_;

  enum : u8 {
    kUnsupportedResourceBit = 1,
    kUnsupportedUnormBit = kUnsupportedResourceBit << 1,
    kUnsupportedSnormBit = kUnsupportedUnormBit << 1,
  };
  u8 unsupported_format_features_used_[64] = {};

  u32 sampler_max_count_;

  xenos::AnisoFilter max_anisotropy_;

  std::unordered_map<SamplerParameters, Sampler, SamplerParameters::Hasher> samplers_;
  std::pair<const SamplerParameters, Sampler>* sampler_used_first_ = nullptr;
  std::pair<const SamplerParameters, Sampler>* sampler_used_last_ = nullptr;
  u32 custom_border_color_sampler_count_ = 0;

  struct ScaledResolveSegment {
    u64 handle = 0, size = 0, retired_submission = 0;
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    objects::HostMemoryBacking host_backing;
  };
  bool segmented_scaled_resolves_ = false;
  ScaledResolveSegments scaled_resolve_segments_;
  std::vector<std::unique_ptr<ScaledResolveSegment>> scaled_resolve_segment_buffers_;
  u64 scaled_resolve_segment_next_id_ = 1;
  u64 scaled_resolve_segment_bytes_ = 0;
  u64 scaled_resolve_segment_budget_ = 0;
  ScaledResolveSegment* FindScaledResolveSegment(u64 handle) const;
  u64 CreateScaledResolveSegment(u64 size);
  void RetireScaledResolveSegment(ScaledResolveSegment& segment);
  void ReclaimScaledResolveSegments(bool all = false);
  void UseScaledResolveSegments(bool write);

  objects::HostMemoryBacking scaled_resolve_host_backing_;
  VkBuffer scaled_resolve_buffer_ = VK_NULL_HANDLE;
  u64 scaled_resolve_buffer_size_ = 0;
#if REX_PLATFORM_IOS
  u64 scaled_resolve_non_segmented_bytes_ = 0;
#endif
  bool scaled_resolve_buffer_sparse_ = false;
  u32 scaled_resolve_buffer_memory_type_ = UINT32_MAX;
  std::vector<VkDeviceMemory> scaled_resolve_buffer_memory_;
  u32 scaled_resolve_sparse_granularity_log2_ = UINT32_MAX;
  std::vector<u64> scaled_resolve_sparse_allocated_;
  bool scaled_resolve_last_usage_write_ = false;
  std::pair<u64, u64> scaled_resolve_last_written_range_{0, 0};
};

}  // namespace rex::gpu::vulkan
