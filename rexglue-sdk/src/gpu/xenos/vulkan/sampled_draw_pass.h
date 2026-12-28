// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <array>
#include <cstdint>

namespace rex::gpu::vulkan {

// A bounded CPU-side receipt for a selected sampled guest draw pass. A group
// contains consecutive guest draws with the same ready pipeline and shaders.
class SampledDrawPass {
 public:
  static constexpr uint32_t kMaxPipelines = 64;
  static constexpr uint32_t kMaxTimedGroups = 32;

  static uint32_t NextGroupWindow(uint32_t first, uint32_t group_count) {
    if (group_count >= first && group_count - first >= kMaxTimedGroups) {
      return first + kMaxTimedGroups;
    }
    return 1;
  }

  struct Key {
    uint64_t pipeline;
    uint64_t vs;
    uint64_t ps;
    bool pipeline_ready;
    uint32_t ps_static_register_bound = 0;
    bool ps_has_dynamic_gpr = false;
    bool operator==(const Key&) const = default;
  };

  struct TextureSigns {
    uint32_t ps_texture_mask = 0;
    bool all_unsigned = false;
    bool slot0_unsigned = false;
    bool unclassified = false;
    bool slot0_sign_observed = false;
    uint32_t slot0_signs = 0;
    bool android_unsigned_eligible = false;
    bool android_unsigned_used = false;
    bool android_unsigned_vertex_eligible = false;
    bool android_unsigned_vertex_used = false;
  };

  struct Counts {
    uint64_t draws = 0;
    uint64_t indexed_draws = 0;
    uint64_t host_elements = 0;
    uint64_t scissor_pixels = 0;
    uint64_t unsigned_draws = 0;
    uint64_t slot0_unsigned_draws = 0;
    uint64_t unclassified_sign_draws = 0;
    uint64_t slot0_sign_observed_draws = 0;
    uint32_t slot0_signs_or = 0;
    uint32_t ps_texture_mask = 0;
    uint64_t android_unsigned_eligible_draws = 0;
    uint64_t android_unsigned_used_draws = 0;
    uint64_t android_unsigned_vertex_eligible_draws = 0;
    uint64_t android_unsigned_vertex_used_draws = 0;
    uint64_t android_unsigned_vertex_eligible_elements = 0;
    uint64_t android_unsigned_vertex_used_elements = 0;

    void Add(uint32_t elements, bool indexed, uint64_t pixels, const TextureSigns& signs) {
      ++draws;
      indexed_draws += indexed;
      host_elements += elements;
      scissor_pixels += pixels;
      unsigned_draws += signs.all_unsigned;
      slot0_unsigned_draws += signs.slot0_unsigned;
      unclassified_sign_draws += signs.unclassified;
      slot0_sign_observed_draws += signs.slot0_sign_observed;
      slot0_signs_or |= signs.slot0_signs;
      ps_texture_mask |= signs.ps_texture_mask;
      android_unsigned_eligible_draws += signs.android_unsigned_eligible;
      android_unsigned_used_draws += signs.android_unsigned_used;
      android_unsigned_vertex_eligible_draws += signs.android_unsigned_vertex_eligible;
      android_unsigned_vertex_used_draws += signs.android_unsigned_vertex_used;
      if (signs.android_unsigned_vertex_eligible) android_unsigned_vertex_eligible_elements += elements;
      if (signs.android_unsigned_vertex_used) android_unsigned_vertex_used_elements += elements;
    }
  };

  struct Pipeline {
    Key key;
    Counts counts;
    uint32_t groups;
    uint32_t first_group;
    uint32_t last_group;
  };

  struct Group {
    Key key{};
    Counts counts;
    uint32_t ordinal = 0;
  };

  void Begin() {
    active_ = true;
    pipeline_count_ = 0;
    current_pipeline_ = kMaxPipelines;
    group_ = {};
    groups_ = 0;
    totals_ = {};
    unavailable_draws_ = 0;
    overflow_draws_ = 0;
    transfer_reuses_ = 0;
  }

  bool Active() const { return active_; }
  bool StartsGroup(const Key& key) const { return !group_.ordinal || !(group_.key == key); }
  void BeginGroup(const Key& key) {
    group_ = {key, {}, ++groups_};
    current_pipeline_ = kMaxPipelines;
    for (uint32_t i = 0; i < pipeline_count_; ++i) {
      if (pipelines_[i].key == key) {
        current_pipeline_ = i;
        break;
      }
    }
    if (current_pipeline_ == kMaxPipelines && pipeline_count_ < kMaxPipelines) {
      current_pipeline_ = pipeline_count_++;
      pipelines_[current_pipeline_] = {key, {}, 0, groups_, groups_};
    }
    if (current_pipeline_ != kMaxPipelines) {
      ++pipelines_[current_pipeline_].groups;
      pipelines_[current_pipeline_].last_group = groups_;
    }
  }

  void Record(uint32_t elements, bool indexed, uint64_t pixels, const TextureSigns& signs) {
    totals_.Add(elements, indexed, pixels, signs);
    group_.counts.Add(elements, indexed, pixels, signs);
    unavailable_draws_ += !group_.key.pipeline_ready;
    if (current_pipeline_ == kMaxPipelines) {
      ++overflow_draws_;
    } else {
      pipelines_[current_pipeline_].counts.Add(elements, indexed, pixels, signs);
    }
  }

  void BreakForTransfer() {
    group_ = {};
    ++transfer_reuses_;
  }
  void End() { active_ = false; }

  const Group& CurrentGroup() const { return group_; }
  const Pipeline& GetPipeline(uint32_t index) const { return pipelines_[index]; }
  uint32_t PipelineCount() const { return pipeline_count_; }
  uint32_t GroupCount() const { return groups_; }
  const Counts& Totals() const { return totals_; }
  uint64_t UnavailableDraws() const { return unavailable_draws_; }
  uint64_t OverflowDraws() const { return overflow_draws_; }
  uint32_t TransferReuses() const { return transfer_reuses_; }

 private:
  std::array<Pipeline, kMaxPipelines> pipelines_{};
  uint32_t pipeline_count_ = 0;
  uint32_t current_pipeline_ = kMaxPipelines;
  Group group_{};
  uint32_t groups_ = 0;
  Counts totals_{};
  uint64_t unavailable_draws_ = 0;
  uint64_t overflow_draws_ = 0;
  uint32_t transfer_reuses_ = 0;
  bool active_ = false;
};

}  // namespace rex::gpu::vulkan
