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
#include "gpu/xenos/host/vulkan/pipeline_compilation_gate.h"
#include "gpu/xenos/vulkan/async_pipeline_state.h"
#include <rex/gpu/native_pipeline_cache.h>

#ifndef XXH_INLINE_ALL
#define XXH_INLINE_ALL
#endif
#include "gpu/xenos/pipeline_completion_queue.h"
#include <xxhash.h>

#include <atomic>
#include <rex/gpu/graphics_preparation.h>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <queue>
#include <set>
#include <thread>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

#include "gpu/xenos/pipeline/shader/spirv_translator.h"
#include <rex/hash.h>
#include <rex/platform.h>
#include "gpu/xenos/host/shader_storage.h"
#include <rex/platform/thread.h>
#include <rex/platform/sync.h>
#include "gpu/xenos/primitive_processor.h"
#include <rex/xenos/register.h>
#include "gpu/xenos/vulkan/render_target_cache.h"
#include "gpu/xenos/vulkan/shader.h"
#include <rex/xenos/packet.h>
#include <rex/xenos/state.h>
#include <rex/utility.h>
#include "gpu/xenos/host/vulkan/api.h"

namespace rex::gpu::vulkan {

class VulkanCommandProcessor;

class VulkanPipelineCache {
 public:
  static constexpr size_t kLayoutUIDEmpty = 0;

  class IPipelineLayoutProvider : public NonCopyable {
   public:
    virtual ~IPipelineLayoutProvider() = default;

    virtual VkPipelineLayout GetPipelineLayout() const = 0;

   protected:
    IPipelineLayoutProvider() = default;
  };

  VulkanPipelineCache(VulkanCommandProcessor& command_processor,
                      const xenos::RegisterFile& register_file,
                      VulkanRenderTargetCache& render_target_cache,
                      VkShaderStageFlags guest_shader_vertex_stages);
  ~VulkanPipelineCache();

  bool Initialize();
  void Shutdown();
  PipelinePreloadResult InitializeShaderStorage(const std::filesystem::path& cache_root,
                                                 u32 title_id, bool blocking);
  void BeginShaderStoragePreparation(const std::filesystem::path& cache_root, u32 title_id);
  bool ServiceShaderStoragePreparation();
  void CancelShaderStoragePreparation();
  void ShutdownShaderStorage();
  void EndSubmission();

  VulkanShader* LoadShader(xenos::ShaderType shader_type, const u32* host_address, u32 dword_count);
  // Analyze shader microcode on the translator thread.
  void AnalyzeShaderUCode(Shader& shader);

  // The shader must have microcode analyzed.
  SPIRVShaderTranslator::Modification GetCurrentVertexShaderModification(
      const Shader& shader, Shader::HostVertexShaderType host_vertex_shader_type,
      u32 interpolator_mask, bool ps_param_gen_used) const;
  SPIRVShaderTranslator::Modification GetCurrentPixelShaderModification(
      const Shader& shader, u32 interpolator_mask, u32 param_gen_pos,
      xenos::reg::RB_DEPTHCONTROL normalized_depth_control) const;

  bool TranslateShaders(VulkanShader::VulkanTranslation* vertex_shader,
                        VulkanShader::VulkanTranslation* pixel_shader);
  bool ConfigurePipeline(
      VulkanShader::VulkanTranslation* vertex_shader, VulkanShader::VulkanTranslation* pixel_shader,
      const PrimitiveProcessor::ProcessingResult& primitive_processing_result,
      xenos::reg::RB_DEPTHCONTROL normalized_depth_control, u32 normalized_color_mask,
      VulkanRenderTargetCache::RenderPassKey render_pass_key, VkPipeline& pipeline_out,
      const IPipelineLayoutProvider*& pipeline_layout_out, void** pipeline_handle_out = nullptr,
      bool ready_only = false);
  bool IsCreatingPipelines() const;
  void GetPipelineAndLayoutByHandle(void* handle, VkPipeline& pipeline_out,
                                    const IPipelineLayoutProvider*& pipeline_layout_out,
                                    bool* is_placeholder_out = nullptr) const;
  bool GetReadyDrawPipelineDescriptionHash(const void* handle, VkPipeline bound_pipeline,
                                           u64& key_out) const;

 private:
  void OpenNativeCache(const std::filesystem::path& root, u32 title_id, bool interlock);
  void SaveNativeCache(const char* reason, bool close = false);
  void CloseNativeCache();
  NativePipelineCacheStore native_store_;
  std::vector<u8> native_loaded_data_;
  static constexpr u64 kNativeCacheEntryKey = 0x564B504950454C49ull;
  REX_PACKED_STRUCT(ShaderStoredHeader, {
    u64 ucode_data_hash;

    u32 ucode_dword_count : 31;
    xenos::ShaderType type : 1;

    static constexpr u32 kVersion = 0x20261017;
  });

  // NOLINTNEXTLINE(performance-enum-size): packed key bit field, MSVC packs per type
  enum class PipelineGeometryShader : u32 {
    kNone,
    kPointList,
    kRectangleList,
    kQuadList,
  };

  // NOLINTNEXTLINE(performance-enum-size): packed key bit field, MSVC packs per type
  enum class PipelinePrimitiveTopology : u32 {
    kPointList,
    kLineList,
    kLineStrip,
    kTriangleList,
    kTriangleStrip,
    kTriangleFan,
    kLineListWithAdjacency,
    kPatchList,
  };

  // NOLINTNEXTLINE(performance-enum-size): packed key bit field, MSVC packs per type
  enum class PipelinePolygonMode : u32 {
    kFill,
    kLine,
    kPoint,
  };

  // NOLINTNEXTLINE(performance-enum-size): packed key bit field, MSVC packs per type
  enum class PipelineBlendFactor : u32 {
    kZero,
    kOne,
    kSrcColor,
    kOneMinusSrcColor,
    kDstColor,
    kOneMinusDstColor,
    kSrcAlpha,
    kOneMinusSrcAlpha,
    kDstAlpha,
    kOneMinusDstAlpha,
    kConstantColor,
    kOneMinusConstantColor,
    kConstantAlpha,
    kOneMinusConstantAlpha,
    kSrcAlphaSaturate,
  };

  // Update PipelineDescription::kVersion if anything is changed!
  REX_PACKED_STRUCT(PipelineRenderTarget, {
    PipelineBlendFactor src_color_blend_factor : 4;
    PipelineBlendFactor dst_color_blend_factor : 4;
    xenos::BlendOp color_blend_op : 3;
    PipelineBlendFactor src_alpha_blend_factor : 4;
    PipelineBlendFactor dst_alpha_blend_factor : 4;
    xenos::BlendOp alpha_blend_op : 3;
    u32 color_write_mask : 4;
    u32 padding : 6;
  });
  static_assert(std::is_trivially_copyable_v<PipelineRenderTarget> &&
                std::has_unique_object_representations_v<PipelineRenderTarget>);

  REX_PACKED_STRUCT(PipelineDescription, {
    u64 vertex_shader_hash;
    u64 vertex_shader_modification;
    /** Zero when there is no pixel shader. */
    u64 pixel_shader_hash;
    u64 pixel_shader_modification;
    VulkanRenderTargetCache::RenderPassKey render_pass_key;

    PipelineGeometryShader geometry_shader : 2;
    PipelinePrimitiveTopology primitive_topology : 3;
    u32 primitive_restart : 1;
    xenos::TessellationMode tessellation_mode : 2;
    u32 depth_clamp_enable : 1;
    PipelinePolygonMode polygon_mode : 2;
    u32 cull_front : 1;
    u32 cull_back : 1;
    u32 front_face_clockwise : 1;
    u32 rasterizer_discard : 1;
    u32 depth_write_enable : 1;
    xenos::CompareFunction depth_compare_op : 3;
    u32 stencil_test_enable : 1;
    xenos::StencilOp stencil_front_fail_op : 3;
    xenos::StencilOp stencil_front_pass_op : 3;
    xenos::StencilOp stencil_front_depth_fail_op : 3;
    xenos::CompareFunction stencil_front_compare_op : 3;
    xenos::StencilOp stencil_back_fail_op : 3;

    xenos::StencilOp stencil_back_pass_op : 3;
    xenos::StencilOp stencil_back_depth_fail_op : 3;
    xenos::CompareFunction stencil_back_compare_op : 3;
    u32 sample_rate_shading : 1;
    u32 padding : 19;

    /** Filled only for the attachments present in the render pass object. */
    PipelineRenderTarget render_targets[xenos::kMaxColorRenderTargets];

    static constexpr u32 kVersion = 0x20260228;
    PipelineDescription() {
      Reset();
    }
    bool operator==(const PipelineDescription& description) const {
      return std::memcmp(this, &description, sizeof(*this)) == 0;
    }
    void Reset() {
      std::memset(this, 0, sizeof(*this));
    }
    u64 GetHash() const {
      return XXH3_64bits(this, sizeof(*this));
    }
    struct Hasher {
      size_t operator()(const PipelineDescription& description) const {
        return static_cast<size_t>(description.GetHash());
      }
    };
  });
  static_assert(std::is_trivially_copyable_v<PipelineDescription> &&
                std::has_unique_object_representations_v<PipelineDescription>);
  REX_PACKED_STRUCT(PipelineStoredDescription, {
    u64 description_hash;
    PipelineDescription description;
  });
  static_assert(std::is_trivially_copyable_v<PipelineStoredDescription> &&
                std::has_unique_object_representations_v<PipelineStoredDescription>);

  static_assert(sizeof(PipelineDescription) == 60);
  static_assert(offsetof(PipelineDescription, render_targets) == 44);
  static_assert(sizeof(PipelineStoredDescription) == 68);

  struct Pipeline {
    // Immutable after insertion into the cache. Receipts follow the selected
    // handle even when a later optional pipeline lookup changes last_pipeline_.
    u64 description_hash = 0;
    std::atomic<VkPipeline> pipeline{VK_NULL_HANDLE};
    /** Owned by VulkanCommandProcessor, which must keep it alive while the cache is active. */
    std::atomic<const IPipelineLayoutProvider*> pipeline_layout{nullptr};
    std::atomic<bool> is_placeholder{false};
    std::atomic<bool> real_pipeline_failed{false};
    // Only true while this speculative job remains queued, not during a driver call.
    std::atomic<bool> android_optional_warmup_queued{false};
    Pipeline() = default;
    Pipeline(const IPipelineLayoutProvider* pipeline_layout_provider)
        : pipeline_layout(pipeline_layout_provider) {}
    Pipeline(const Pipeline& other)
        : description_hash(other.description_hash),
          pipeline(other.pipeline.load(std::memory_order_acquire)),
          pipeline_layout(other.pipeline_layout.load(std::memory_order_acquire)),
          is_placeholder(other.is_placeholder.load(std::memory_order_acquire)),
          real_pipeline_failed(other.real_pipeline_failed.load(std::memory_order_acquire)),
          android_optional_warmup_queued(
              other.android_optional_warmup_queued.load(std::memory_order_acquire)) {}
    Pipeline& operator=(const Pipeline& other) {
      if (this == &other) {
        return *this;
      }
      description_hash = other.description_hash;
      pipeline.store(other.pipeline.load(std::memory_order_acquire), std::memory_order_release);
      pipeline_layout.store(other.pipeline_layout.load(std::memory_order_acquire),
                            std::memory_order_release);
      is_placeholder.store(other.is_placeholder.load(std::memory_order_acquire),
                           std::memory_order_release);
      real_pipeline_failed.store(other.real_pipeline_failed.load(std::memory_order_acquire),
                                 std::memory_order_release);
      android_optional_warmup_queued.store(
          other.android_optional_warmup_queued.load(std::memory_order_acquire),
          std::memory_order_release);
      return *this;
    }
  };

  /** Creation request passed from the command processor thread to the creation threads. */
  struct PipelineCreationArguments {
    u8 priority = 0;
    bool android_optional = false;
    bool android_optional_warmup = false;
    u32 android_optional_warmup_order = 0;
    u64 preload_identity = kNoPreloadIdentity;
    std::pair<const PipelineDescription, Pipeline>* pipeline = nullptr;
    const IPipelineLayoutProvider* pipeline_layout = nullptr;
    const VulkanShader::VulkanTranslation* vertex_shader = nullptr;
    const VulkanShader::VulkanTranslation* pixel_shader = nullptr;
    VkShaderModule tessellation_vertex_shader = VK_NULL_HANDLE;
    VkShaderModule tessellation_control_shader = VK_NULL_HANDLE;
    u32 tessellation_patch_control_points = 0;
    VkShaderModule geometry_shader = VK_NULL_HANDLE;
    /** VK_NULL_HANDLE when dynamic rendering is used. */
    VkRenderPass render_pass = VK_NULL_HANDLE;
  };
  struct PipelineCreationArgumentsPriorityComparator {
    bool operator()(const PipelineCreationArguments& a, const PipelineCreationArguments& b) const {
      // Required work always precedes speculative Android variants. A live
      // optional request also takes precedence over a cold-catalogue warmup.
      return detail::IsLowerPipelineCreationPriority(
          {a.priority, a.android_optional, a.android_optional_warmup, a.android_optional_warmup_order},
          {b.priority, b.android_optional, b.android_optional_warmup, b.android_optional_warmup_order});
    }
  };

  union TessellationControlShaderKey {
    u32 key;
    struct {
      Shader::HostVertexShaderType host_vertex_shader_type : Shader::kHostVertexShaderTypeBitCount;
      xenos::TessellationMode tessellation_mode : 2;
    };

    TessellationControlShaderKey() : key(0) { REX_STATIC_ASSERT_SIZE(*this, sizeof(key)); }

    using Hasher = rex::KeyHasher<TessellationControlShaderKey>;
    bool operator==(const TessellationControlShaderKey& other_key) const {
      return key == other_key.key;
    }
  };

  union GeometryShaderKey {
    u32 key;
    struct {
      PipelineGeometryShader type : 2;
      u32 interpolator_count : 5;
      u32 user_clip_plane_count : 3;
      u32 user_clip_plane_cull : 1;
      u32 has_vertex_kill_and : 1;
      u32 has_point_size : 1;
      u32 has_point_coordinates : 1;
      /** PA_CL_CLIP_CNTL::ps_ucp_mode for point primitives. */
      u32 point_ps_ucp_mode : 2;
    };

    GeometryShaderKey() : key(0) { REX_STATIC_ASSERT_SIZE(*this, sizeof(key)); }

    using Hasher = rex::KeyHasher<GeometryShaderKey>;
    bool operator==(const GeometryShaderKey& other_key) const { return key == other_key.key; }
    bool operator!=(const GeometryShaderKey& other_key) const { return !(*this == other_key); }
  };

  VulkanShader* LoadShader(xenos::ShaderType shader_type, const u32* host_address, u32 dword_count,
                           u64 data_hash);

  // Can be called from multiple threads.
  bool TranslateAnalyzedShader(SPIRVShaderTranslator& translator,
                               VulkanShader::VulkanTranslation& translation);

  void WritePipelineRenderTargetDescription(xenos::reg::RB_BLENDCONTROL blend_control,
                                            u32 write_mask,
                                            PipelineRenderTarget& render_target_out) const;
  bool GetCurrentStateDescription(
      const VulkanShader::VulkanTranslation* vertex_shader,
      const VulkanShader::VulkanTranslation* pixel_shader,
      const PrimitiveProcessor::ProcessingResult& primitive_processing_result,
      xenos::reg::RB_DEPTHCONTROL normalized_depth_control, u32 normalized_color_mask,
      VulkanRenderTargetCache::RenderPassKey render_pass_key,
      PipelineDescription& description_out) const;

  bool SupportsNativeMultimeshVertexInput(u64 shader_hash) const;
  bool SupportsAndroidUnsignedVertexTextures(u64 shader_hash) const;
  bool IsPipelineSupported(const PipelineDescription& description) const;

  static bool GetGeometryShaderKey(PipelineGeometryShader geometry_shader_type,
                                   SPIRVShaderTranslator::Modification vertex_shader_modification,
                                   SPIRVShaderTranslator::Modification pixel_shader_modification,
                                   GeometryShaderKey& key_out);
  static u32 GetTessellationPatchControlPointCount(
      Shader::HostVertexShaderType host_vertex_shader_type,
      xenos::TessellationMode tessellation_mode);
  VkShaderModule GetTessellationVertexShader(bool adaptive);
  VkShaderModule GetTessellationControlShader(Shader::HostVertexShaderType host_vertex_shader_type,
                                              xenos::TessellationMode tessellation_mode);
  VkShaderModule GetGeometryShader(GeometryShaderKey key);
  bool TryGetPipelineCreationArgumentsForDescription(
      const PipelineDescription& description,
      std::pair<const PipelineDescription, Pipeline>* pipeline,
      PipelineCreationArguments& creation_arguments, bool for_placeholder = false);

  /**
   * Creates the pipeline. Callable from creation threads once the shaders are translated and the
   * pipeline layout and render pass object (unless dynamic rendering is used) are available.
   *
   * @param fragment_shader_override Replaces the fragment shader, or VK_NULL_HANDLE for none.
   * @return True on success.
   */
  bool CreatePipeline(const PipelineCreationArguments& creation_arguments,
                      VkShaderModule fragment_shader_override = VK_NULL_HANDLE,
                      bool defer_publication = false, bool background_preparation = false);
  PipelineCompilationGate compilation_gate_;
  void CreationThread(size_t thread_index);
  void CreateQueuedPipelinesOnProcessorThread();
  void PublishCompletedPipelines();
  void ProcessDeferredPipelineDestructions(bool force_all);

  PipelinePreloadResult shader_storage_preload_result_;

  // Generation-owned preparation pools and bounded service slices.
  bool OpenShaderStorage(const std::filesystem::path& cache_root, u32 title_id);
  size_t TranslatePreparationShaders(size_t max_count);
  size_t EnqueuePreparationPipelines(size_t max_count);
  size_t CreatePreparationPipelinesOnProcessorThread(size_t max_count);
  void PreparationCreationThread(size_t thread_index);
  void StartPreparationWorkers();
  void ShutdownPreparationWorkers();
  void FinishShaderStoragePreparation(GraphicsPreparationPhase terminal_phase);
#if REX_PLATFORM_ANDROID
  void StartAndroidOptionalWarmup();
  void ServiceAndroidOptionalWarmup();
  bool QueueAndroidOptionalWarmup(const PipelineDescription& description, u32 order);
  void PromoteAndroidOptionalWarmup(Pipeline& pipeline);
  void StopAndroidOptionalWarmup();
  void FinishAndroidOptionalWarmup(const char* reason);

  std::vector<PipelineDescription> android_optional_warmup_candidates_;
  std::chrono::steady_clock::time_point android_optional_warmup_deadline_;
  size_t android_optional_warmup_next_ = 0;
  size_t android_optional_warmup_queued_ = 0;
  size_t android_optional_warmup_skipped_ = 0;
  size_t android_optional_warmup_cancelled_ = 0;
  size_t android_optional_warmup_promoted_ = 0;
  size_t android_optional_warmup_audio_deferred_slices_ = 0;
  size_t android_optional_warmup_ready_ = 0;
  bool android_optional_warmup_active_ = false;
  // Protected by creation_request_lock_.
  size_t android_optional_warmup_pending_ = 0;
  size_t android_optional_warmup_failed_ = 0;
#endif

  std::atomic<bool> preparation_running_{false};
  bool preparation_blocking_ = false;
  bool preparation_cancelled_ = false;
  size_t pipelines_already_present_ = 0;
  std::vector<PipelineStoredDescription> preparation_descriptions_;
  std::vector<std::pair<u64, u64>> preparation_translations_;
  size_t preparation_next_translation_ = 0;
  std::vector<PipelineCreationArguments> preparation_creations_;
  size_t preparation_next_creation_ = 0;
  // Bounded work per service slice: a translation costs tens of milliseconds and
  // a driver pipeline creation more, so both get small batches and the workers
  // carry the rest while the command processor thread returns to submissions.
  static constexpr size_t kPreparationTranslationBatch = 1;
  static constexpr size_t kPreparationEnqueueBatch = 16;
  static constexpr size_t kPreparationCreationBatch = 2;
  std::mutex preparation_creation_lock_;
  std::condition_variable preparation_creation_cond_;
  std::priority_queue<PipelineCreationArguments, std::vector<PipelineCreationArguments>,
                      PipelineCreationArgumentsPriorityComparator>
      preparation_creation_queue_;
  size_t preparation_creation_busy_ = 0;
  bool preparation_creation_shutdown_ = false;
  std::vector<std::unique_ptr<rex::platform::Thread>> preparation_creation_threads_;
#if REX_PLATFORM_ANDROID
  // Only preparation workers contribute; the processor reads after joining them.
  std::atomic<u64> preparation_feedback_requested_{0};
  std::atomic<u64> preparation_feedback_valid_{0};
  std::atomic<u64> preparation_feedback_hits_{0};
  std::atomic<u64> preparation_feedback_duration_ns_{0};
  std::atomic<u64> preparation_feedback_hit_duration_ns_{0};
#endif

  VulkanCommandProcessor& command_processor_;
  const xenos::RegisterFile& register_file_;
  VulkanRenderTargetCache& render_target_cache_;
  VkShaderStageFlags guest_shader_vertex_stages_;

  string::StringBuffer ucode_disasm_buffer_;
  std::unique_ptr<SPIRVShaderTranslator> shader_translator_;
  // Bit N indicates native vertex-buffer support for N raw uint32 components.
  u32 native_multimesh_vertex_input_format_mask_ = 0;

  struct LayoutUID {
    size_t uid;
    size_t vector_span_offset;
    size_t vector_span_length;
  };
  std::mutex layouts_mutex_;
  std::vector<VulkanShader::TranslatedTextureBinding> texture_binding_layouts_;
  /** Keys are XXH3 hashes of layouts, collisions resolved through texture_binding_layouts_. */
  std::unordered_multimap<u64, LayoutUID, rex::IdentityHasher<u64>> texture_binding_layout_map_;

  std::unordered_map<u64, std::unique_ptr<VulkanShader>, rex::IdentityHasher<u64>> shaders_;

  /** Holds VK_NULL_HANDLE when creation failed. */
  std::unordered_map<GeometryShaderKey, VkShaderModule, GeometryShaderKey::Hasher>
      geometry_shaders_;

  bool tessellation_indexed_vertex_shader_attempted_ = false;
  VkShaderModule tessellation_indexed_vertex_shader_ = VK_NULL_HANDLE;
  bool tessellation_adaptive_vertex_shader_attempted_ = false;
  VkShaderModule tessellation_adaptive_vertex_shader_ = VK_NULL_HANDLE;
  std::unordered_map<TessellationControlShaderKey, VkShaderModule,
                     TessellationControlShaderKey::Hasher>
      tessellation_control_shaders_;

  VkShaderModule depth_only_fragment_shader_ = VK_NULL_HANDLE;
  VkShaderModule placeholder_pixel_shader_ = VK_NULL_HANDLE;
  VkShaderModule depth_float24_truncate_fragment_shader_ = VK_NULL_HANDLE;
  VkShaderModule depth_float24_round_fragment_shader_ = VK_NULL_HANDLE;

  std::unordered_map<PipelineDescription, Pipeline, PipelineDescription::Hasher> pipelines_;

  const std::pair<const PipelineDescription, Pipeline>* last_pipeline_ = nullptr;
  /** Pairs of submission index and pipeline. */
  std::deque<std::pair<u64, VkPipeline>> deferred_destroy_pipelines_;
  std::mutex deferred_destroy_lock_;

  void StorageWriteThread();
  gpu::ShaderStorage<Shader, PipelineStoredDescription> storage_;

  // Call with creation_request_lock_ held. Optional tasks do not participate in
  // the synchronous submission completion gate.
  bool HasRequiredCreationPendingLocked() const {
    return detail::HasRequiredPipelineCreation(creation_queue_.size(), creation_threads_busy_,
                                               android_optional_creations_pending_);
  }

  mutable std::mutex creation_request_lock_;
  std::condition_variable creation_request_cond_;
  std::priority_queue<PipelineCreationArguments, std::vector<PipelineCreationArguments>,
                      PipelineCreationArgumentsPriorityComparator>
      creation_queue_;
  size_t creation_threads_busy_ = 0;
  // Queued and running optional Android variants never require a guest draw to wait.
  size_t android_optional_creations_pending_ = 0;
  bool startup_loading_ = false;
  std::unique_ptr<rex::platform::Event> creation_completion_event_;
  bool creation_completion_set_event_ = false;
  size_t creation_threads_shutdown_from_ = SIZE_MAX;
  std::vector<std::unique_ptr<rex::platform::Thread>> creation_threads_;

  struct CompletedPipeline {
    Pipeline* target;
    VkPipeline pipeline;
    const IPipelineLayoutProvider* layout;
    bool android_optional_warmup = false;
  };
  PipelineCompletionQueue<CompletedPipeline> completed_pipelines_;
};

}  // namespace rex::gpu::vulkan
