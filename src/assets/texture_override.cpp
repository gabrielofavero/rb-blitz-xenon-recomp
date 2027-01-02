// SPDX-License-Identifier: GPL-2.0-only
#include "assets/texture_override.h"

#include <algorithm>
#include <atomic>
#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <rex/gpu/texture_override.h>
#include <rex/logging/log_category.h>
#include <rex/module.h>

#include "assets/texture_codec.h"
#include "assets/input_font_atlas.h"
#include "controller_schemes/schemes.h"

#include <rex/hid/input_system.h>

#if defined(RB_BLITZ_ANDROID)
#include <sys/system_properties.h>
#endif
#include "input/effective_input.h"
#include "input/last_device.h"
#include "profile/face_buttons.h"
#include "settings/schema.h"
#include "ui/input_font_scene.h"

namespace rb_blitz::assets {
namespace {

bool DecodeSchemePngTimed(const std::filesystem::path& path,
                          controller_schemes::Image* image, std::string* why) {
  const auto started = std::chrono::steady_clock::now();
  const bool decoded = controller_schemes::DecodePngWic(path, image, why);
  const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now() - started).count();
  if (elapsed >= 500)
    REXLOG_WARN("controller_schemes: slow image '{}' decode_ms={} success={}",
                path.string(), elapsed, decoded);
  return decoded;
}

void LogSchemeDiscovery(const std::filesystem::path& folder, bool begin,
                        bool accepted, uint64_t elapsed_ms) {
  if (begin)
    REXLOG_INFO("controller_schemes: loading package '{}'", folder.string());
  else
    REXLOG_INFO("controller_schemes: package '{}' accepted={} elapsed_ms={}",
                folder.string(), accepted, elapsed_ms);
}

std::optional<uint64_t> HashFromEnv(const char* name) {
  const char* value = std::getenv(name);
  if (!value || !*value) return std::nullopt;
  try {
    std::size_t used = 0;
    const uint64_t result = std::stoull(value, &used, 16);
    if (used == std::string(value).size()) return result;
  } catch (...) {}
  REXLOG_WARN("texture_override: invalid hex hash in {}", name);
  return std::nullopt;
}

uint64_t ContentHash(const uint8_t* bytes, std::size_t size) {
  uint64_t hash = 14695981039346656037ull;
  for (std::size_t i = 0; i < size; ++i) {
    hash = (hash ^ bytes[i]) * 1099511628211ull;
  }
  return hash;
}

// Reproduced from the owner's 360 scene bytes with the SDK's tiled 2D layout,
// then checked against P1's guest trace. These hashes identify all eight pad
// slots independently, including the four not visited in the first P1 run.
constexpr std::pair<uint64_t, const char*> kPadFingerprints[] = {
    {0x1607043F166B232Dull, "xbox_0"}, {0x06FFB32889EA3A64ull, "xbox_1"},
    {0x54855E715F650967ull, "xbox_2"}, {0x66AE0BAD190B484Dull, "xbox_3"},
    {0x4747E8979C00EEFBull, "ps_0"}, {0xC6948849BBEEB180ull, "ps_1"},
    {0xF2158119E803554Eull, "ps_2"}, {0x86AAF3CCA6CE2365ull, "ps_3"},
};
constexpr uint64_t kButtonFingerprint = 0x3F044908A62A89ADull;
constexpr uint64_t kExtraIconsFingerprint = 0x1163F9F7F2FFF53Dull;

using Levels = std::vector<std::vector<uint8_t>>;
using CalibrationLevels = std::array<Levels, 2>;

CalibrationLevels ComposeCalibrationPair(const controller_schemes::Scheme& scheme,
                                         const controller_schemes::InputImage* entry) {
  CalibrationLevels levels;
  if (!entry || !scheme.calibration_pairs.contains(entry->id)) return levels;
  controller_schemes::Image released, pressed;
  std::string why;
  if (controller_schemes::LoadCalibrationImage(scheme, *entry, false,
          DecodeSchemePngTimed, &released, &why) &&
      controller_schemes::LoadCalibrationImage(scheme, *entry, true,
          DecodeSchemePngTimed, &pressed, &why)) {
    levels[0] = controller_schemes::ComposeCalibration(released);
    levels[1] = controller_schemes::ComposeCalibration(pressed);
  } else REXLOG_WARN("calibration: cannot load {} art: {}", entry->id, why);
  return levels;
}

CalibrationLevels ComposeCalibrationIcon(const controller_schemes::Registry& registry,
                                         const input::icons::Icon& icon) {
  CalibrationLevels levels;
  const auto originals = ui::input_font::OriginalCalibrationButtons();
  const auto& source = icon.source;
  if (icon.scheme == "playstation-3" && source.kind == profile::remap::SourceKind::kPad &&
      source.name == "a" && originals) {
    levels[0] = (*originals)[2];
    levels[1] = (*originals)[3];
  } else if (icon.art == input::icons::Art::kUnbound) {
    controller_schemes::Image blank{256, 256, std::vector<uint8_t>(256u * 256u * 4u)};
    levels[0] = controller_schemes::ComposeCalibration(blank);
    levels[1] = levels[0];
  } else {
    const controller_schemes::Scheme* scheme = nullptr;
    if (source.kind == profile::remap::SourceKind::kKey ||
        source.kind == profile::remap::SourceKind::kMouse) {
      if (registry.has_keyboard_mouse) scheme = &registry.keyboard_mouse;
    } else scheme = registry.Find(icon.scheme);
    if (scheme) {
      const char* prefix = source.kind == profile::remap::SourceKind::kPad ? "pad:" :
                           source.kind == profile::remap::SourceKind::kSdl ? "sdl:" :
                           source.kind == profile::remap::SourceKind::kMouse ? "mouse:" : "key:";
      levels = ComposeCalibrationPair(*scheme, scheme->InputFor(std::string(prefix) + source.name));
    }
  }
  return levels;
}

struct FontVariant {
  Levels retail;
  Levels private_font;
  CalibrationLevels calibration;
};
using OverdriveIcons = std::array<std::shared_ptr<const input::icons::Icon>,
                                 loading::kOverdriveIcons.size()>;
struct FontJob {
  uint64_t revision = 0;
  std::string scheme;
  std::vector<input::icons::Icon> rows;
  std::array<std::vector<input::icons::Icon>, 3> hints;
  std::array<input::icons::Icon, 3> calibration;
  std::shared_ptr<const std::vector<uint8_t>> original_font;
  std::shared_ptr<const std::vector<uint8_t>> original_buttons;
  OverdriveIcons loading_overdrive;
};
struct FontResult {
  uint64_t revision = 0;
  bool valid = true;
  uint32_t loading_overdrive_mask = 0;
  std::array<FontVariant, 3> variants;
  CalibrationLevels touch_calibration;
};

std::string_view QuestLayout() {
#if defined(RB_BLITZ_ANDROID)
  static const std::string_view layout = []() -> std::string_view {
    char model[PROP_VALUE_MAX]{};
    __system_property_get("ro.product.model", model);
    const std::string_view name(model);
    if (name == "Quest 2" || name == "Oculus Quest 2" || name == "Meta Quest 2")
      return "meta-quest-2";
    if (name == "Quest 3" || name == "Meta Quest 3" || name == "Quest 3S" ||
        name == "Meta Quest 3S")
      return "meta-quest-3";
    return "retail";
  }();
  return layout;
#else
  return "retail";
#endif
}

std::string_view DetectedControllerLayout(rex::hid::IInputSystem* input) {
  if (!input) return QuestLayout();
  const auto pad = input->GetPadInfo(0);
  if (!pad) return QuestLayout();

  if (pad->vendor == 0x28de && pad->product == 0x1205) return "steam-deck";
  if (pad->vendor == 0x057e) {
    switch (pad->product) {
      case 0x2066:
      case 0x2067:
      case 0x2068: return "nintendo-switch-2-joycon";
      case 0x2069: return "nintendo-switch-2-pro-controller";
    }
  }
  if (pad->vendor == 0x2833) return QuestLayout();

  using rex::hid::PadType;
  switch (pad->type) {
    case PadType::kXOne: return "xbox-series";
    case PadType::kPS3: return "playstation-3";
    case PadType::kPS4: return "playstation-4";
    case PadType::kPS5: return "playstation-5";
    case PadType::kSwitchPro: return "nintendo-switch-pro-controller";
    case PadType::kSwitchJoyCon: return "nintendo-switch-joycon";
    default: return "retail";
  }
}

class SchemeOverride final : public rex::gpu::ITextureOverrideProvider {
  using Pads = std::map<uint64_t, Levels>;
  static void PrepareLayout(const controller_schemes::Scheme& scheme, Pads& pads, Levels& icons) {
    for (const auto& [hash, id] : kPadFingerprints) {
      if (const auto* image = scheme.Pad(id))
        pads[hash] = controller_schemes::ComposePad(*image, 7);
    }
    if (scheme.has_icons) icons = controller_schemes::ComposeIcons(scheme.icons, 11);
  }

#if defined(RB_BLITZ_XBOX_UWP)
  // Encoding the Series pads on the graphics thread stalls a live reconnect.
  // After publication only Poll touches the cached mip chains.
  void PrepareSeriesLayout() {
    std::call_once(series_ready_, [this] {
      if (const auto* scheme = registry_.Find("xbox-series"))
        PrepareLayout(*scheme, series_pads_, series_icons_);
    });
  }
  std::once_flag series_ready_;
  Pads series_pads_;
  Levels series_icons_;
#endif

 public:
  explicit SchemeOverride(controller_schemes::Registry registry)
      : registry_(std::move(registry)) {
    worker_ = std::jthread([this](std::stop_token stop) { PrepareFonts(stop); });
  }
  ~SchemeOverride() override {
    worker_.request_stop();
    worker_cv_.notify_all();
  }
  const controller_schemes::Registry* Registry() const { return &registry_; }
  bool Select(const std::string& id, uint64_t* ticket) {
    const auto available = AvailableLayout(id);
    if (available != id) return false;
    std::lock_guard lock(pending_mutex_);
    QueueLayout(available, ticket);
    return true;
  }
  void ConfigureLayout(const std::string& layout, uint64_t* ticket) {
    const auto available = AvailableLayout(layout);
    std::lock_guard lock(pending_mutex_);
    if (ticket || available != requested_layout_) QueueLayout(available, ticket);
  }
  std::optional<ControllerSchemeProgress> LatestApplied() {
    std::lock_guard lock(pending_mutex_);
    return completion_.LatestApplied();
  }
  void PublishIcons(std::string signature, std::vector<input::icons::Icon> icons) {
    std::lock_guard lock(pending_mutex_);
    if (signature == last_icon_signature_) return;
    last_icon_signature_ = signature;
    pending_icons_ = std::move(icons);
    has_pending_icons_ = true;
  }
  void PublishLoadingOverdrive(size_t index, std::shared_ptr<const input::icons::Icon> icon) {
    std::lock_guard lock(pending_mutex_);
    pending_loading_overdrive_[index] = std::move(icon);
  }
  bool LoadingOverdriveReady(size_t index) const {
    return index < loading::kOverdriveIcons.size() &&
        (loading_overdrive_ready_.load() & (1u << index));
  }
  void PublishHints(std::string signature,
                    std::array<std::vector<input::icons::Icon>, 3> variants,
                    std::array<input::icons::Icon, 3> calibration,
                    input::icons::Family active_family) {
    std::lock_guard lock(pending_mutex_);
    if (signature == last_hint_signature_ && active_family == last_active_family_) return;
    const bool content_changed = signature != last_hint_signature_;
    last_hint_signature_ = std::move(signature);
    last_active_family_ = active_family;
    if (content_changed) {
      pending_hints_ = std::move(variants);
      pending_calibration_ = std::move(calibration);
    }
    pending_hint_content_changed_ |= content_changed;
    pending_active_family_ = active_family;
    has_pending_hints_ = true;
  }
  void PrepareFonts(std::stop_token stop) {
#if defined(RB_BLITZ_XBOX_UWP)
    PrepareSeriesLayout();
#endif
    while (!stop.stop_requested()) {
      FontJob job;
      {
        std::unique_lock lock(worker_mutex_);
        worker_cv_.wait(lock, [&] { return stop.stop_requested() || pending_job_.has_value(); });
        if (stop.stop_requested()) return;
        job = std::move(*pending_job_);
        pending_job_.reset();
      }
      FontResult result;
      result.revision = job.revision;
      const auto* tap = registry_.has_touch ? registry_.touch.InputFor("touch:tap") : nullptr;
      if (tap) result.touch_calibration = ComposeCalibrationPair(registry_.touch, tap);
      const auto* scheme = registry_.Find(job.scheme);
      for (size_t family = 0; family < result.variants.size(); ++family) {
        input::icons::Icon blank;
        blank.art = input::icons::Art::kBuiltIn;
        blank.width = blank.height = 1;
        blank.rgba = {0, 0, 0, 0};
        std::vector<input::icons::Icon> icons(ui::input_font::kIconCount, blank);
        for (size_t i = 0; i < job.rows.size(); ++i)
          icons[ui::input_font::RowGlyphIndex(static_cast<uint32_t>(i))] = job.rows[i];
        for (size_t i = 0; i < job.hints[family].size() && i < ui::input_font::kHintCount; ++i)
          icons[ui::input_font::kHintFirst + i] = job.hints[family][i];
        if (tap) {
          auto& icon = icons[ui::input_font::kCalibrationTapIcon];
          icon = {};
          icon.art = input::icons::Art::kPackageImage;
          icon.width = tap->image.width;
          icon.height = tap->image.height;
          icon.rgba = tap->image.rgba;
        }
        auto& variant = result.variants[family];
        Levels composed;
        const bool retail_ready = input_font_atlas::Compose(*job.original_font, *job.original_buttons,
                                                            scheme, icons, &composed) &&
            input_font_atlas::ComposeRetail(*job.original_font, composed, &variant.retail);
        icons.resize(ui::input_font::kAtlasIconCount, blank);
        for (size_t i = 0; i < job.loading_overdrive.size(); ++i) {
          if (!job.loading_overdrive[i]) continue;
          icons[ui::input_font::kLoadingOverdriveFirstTile + i] = *job.loading_overdrive[i];
          result.loading_overdrive_mask |= 1u << i;
        }
        if (!retail_ready ||
            !input_font_atlas::ComposePrivate(*job.original_buttons, scheme, icons,
                                               &variant.private_font)) {
          result.valid = false;
          REXLOG_WARN("input_icons: background font preparation failed for family {}", family);
        }
        variant.calibration = ComposeCalibrationIcon(registry_, job.calibration[family]);
      }
      REXLOG_INFO("input_icons: prepared controller, keyboard and mouse font variants revision={}",
                  result.revision);
      {
        std::lock_guard lock(worker_mutex_);
        completed_job_ = std::move(result);
      }
    }
  }
  bool Poll() override {
    bool changed = false;
    const bool using_touch = input::last_device::Current().using_touch;
    const bool touch_changed = using_touch != using_touch_;
    using_touch_ = using_touch;
    std::string next;
    uint64_t next_ticket = 0;
    std::vector<input::icons::Icon> icons;
    std::array<std::vector<input::icons::Icon>, 3> hints;
    std::array<input::icons::Icon, 3> calibration;
    bool rows_changed = false;
    bool hints_changed = false;
    bool family_changed = false;
    bool overdrive_changed = false;
    {
      std::lock_guard lock(pending_mutex_);
      next = std::move(pending_);
      pending_.clear();
      next_ticket = std::exchange(pending_ticket_, 0);
      for (size_t i = 0; i < pending_loading_overdrive_.size(); ++i) {
        if (!pending_loading_overdrive_[i]) continue;
        loading_overdrive_[i] = std::move(pending_loading_overdrive_[i]);
        overdrive_changed = true;
      }
      if (has_pending_icons_) {
        icons = std::move(pending_icons_);
        has_pending_icons_ = false;
        rows_changed = true;
      }
      if (has_pending_hints_) {
        if (pending_hint_content_changed_) {
          hints = std::move(pending_hints_);
          calibration = std::move(pending_calibration_);
          hints_changed = true;
          pending_hint_content_changed_ = false;
        }
        family_changed = active_family_ != pending_active_family_;
        active_family_ = pending_active_family_;
        has_pending_hints_ = false;
      }
    }
    const bool scheme_changed = !next.empty() && next != selected_;
    if (scheme_changed) {
#if defined(RB_BLITZ_XBOX_UWP)
      if (selected_ == "xbox-series") {
        series_pads_.swap(pads_);
        series_icons_.swap(icons_);
      }
#endif
      selected_ = std::move(next);
      buttons_.clear();
      for (auto& levels : header_buttons_) levels.clear();
      icons_.clear();
      pads_.clear();
      logged_.clear();
      const auto* scheme = registry_.Find(selected_);
      if (scheme) {
        const auto start = std::chrono::steady_clock::now();
#if defined(RB_BLITZ_XBOX_UWP)
        if (selected_ == "xbox-series") {
          PrepareSeriesLayout();
          series_pads_.swap(pads_);
          series_icons_.swap(icons_);
        } else
#endif
        {
          PrepareLayout(*scheme, pads_, icons_);
        }
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start);
        REXLOG_INFO("controller_schemes: selected '{}' with {} prepared pad texture(s) in {} ms",
                    selected_, pads_.size(), elapsed.count());
      }
    }
    bool retail_ps_pads_ready = false;
    if (const auto* scheme = registry_.Find(selected_);
        scheme && scheme->use_retail_ps_pads && pads_.empty()) {
      // The Xbox preset page requests xbox_0..3. This layout reuses the PS
      // textures in the installed 360 scene without exporting pad PNGs.
      if (const auto original = ui::input_font::OriginalPsPadsBc3()) {
        for (size_t index = 0; index < original->size(); ++index)
          pads_[kPadFingerprints[index].first] = (*original)[index];
        retail_ps_pads_ready = true;
        REXLOG_INFO("controller_schemes: selected '{}' maps xbox_0..3 to retail ps_0..3",
                    selected_);
      }
    }
    if (rows_changed || hints_changed) {
      if (!icons.empty()) row_icons_ = std::move(icons);
      if (hints_changed) {
        hint_variants_ = std::move(hints);
        calibration_icons_ = std::move(calibration);
        for (auto& levels : header_buttons_) levels.clear();
      }
    }
    if (scheme_changed || rows_changed || hints_changed || overdrive_changed) ++font_revision_;
    if (font_revision_ != queued_font_revision_ && !hint_variants_[0].empty()) {
      const auto original_font = ui::input_font::OriginalBc3();
      const auto original_buttons = ui::input_font::OriginalButtonsBc3();
      if (original_font && original_buttons) {
        FontJob job;
        job.revision = font_revision_;
        job.scheme = selected_;
        job.rows = row_icons_;
        job.hints = hint_variants_;
        job.calibration = calibration_icons_;
        job.original_font = original_font;
        job.original_buttons = original_buttons;
        job.loading_overdrive = loading_overdrive_;
        {
          std::lock_guard lock(worker_mutex_);
          pending_job_ = std::move(job);
        }
        queued_font_revision_ = font_revision_;
        worker_cv_.notify_one();
      }
    }
    bool fonts_ready = false;
    {
      std::lock_guard lock(worker_mutex_);
      if (completed_job_ && completed_job_->revision == font_revision_) {
        if (completed_job_->valid) installed_font_revision_ = font_revision_;
        font_variants_ = std::move(completed_job_->variants);
        touch_calibration_ = std::move(completed_job_->touch_calibration);
        loading_overdrive_ready_.store(completed_job_->valid ? completed_job_->loading_overdrive_mask : 0);
        completed_job_.reset();
        fonts_ready = true;
      } else if (completed_job_) completed_job_.reset();
    }
    if (scheme_changed || family_changed || touch_changed || hints_changed || fonts_ready || retail_ps_pads_ready ||
        refresh_font_after_buttons_) {
      refresh_font_after_buttons_ = false;
      changed = true;
    }
    {
      std::lock_guard lock(pending_mutex_);
      if (next_ticket) {
        const uint64_t required_font_revision =
            queued_font_revision_ == font_revision_ &&
            installed_font_revision_ < font_revision_ ? font_revision_ : 0;
        completion_.Selected(next_ticket, selected_, required_font_revision);
      }
      completion_.Complete(installed_font_revision_);
    }
    return changed;
  }
  bool GetOverride(const rex::gpu::TextureOverrideRequest& request,
                   std::span<const uint8_t> guest_bytes,
                   std::vector<std::vector<uint8_t>>& host_levels,
                   bool& refresh_target) override {
    const auto* guest_data = guest_bytes.data();
    const uint64_t hash = ContentHash(guest_data, request.guest_base_size);
    int calibration_slot = -1;
    if (request.width == 256 && request.height == 256 &&
        request.guest_base_size == 256u * 256u) {
      if (const auto original = ui::input_font::OriginalCalibrationButtons()) {
        const auto known = calibration_hashes_.find(hash);
        if (known != calibration_hashes_.end()) calibration_slot = known->second;
        else {
          for (size_t i = 0; i < original->size(); ++i) {
            const auto& expected = (*original)[i][0];
            if (expected.size() != request.guest_base_size) continue;
            const auto difference = controller_schemes::FirstBc3BaseDifference(
                guest_bytes, 256, request.tiled, uint32_t(request.endianness), expected);
            if (difference == expected.size()) {
              calibration_slot = int(i);
              break;
            }
          }
          calibration_hashes_[hash] = calibration_slot;
        }
      }
    }
    const bool button = request.width == 512 && request.height == 512 &&
                        hash == kButtonFingerprint;
    const bool icons = request.width == 1024 && request.height == 512 &&
                       hash == kExtraIconsFingerprint;
    const char* pad_slot = nullptr;
    if (request.width == 1024 && request.height == 1024) {
      for (const auto& [fingerprint, slot] : kPadFingerprints) {
        if (hash == fingerprint) {
          pad_slot = slot;
          break;
        }
      }
    }
    const auto retail_original = ui::input_font::OriginalBc3();
    const auto private_original = ui::input_font::PrivateBc3();
    if (original_buttons_.empty()) {
      if (const auto source_buttons = ui::input_font::OriginalButtonsBc3())
        original_buttons_ = *source_buttons;
    }
    auto matches_font = [&](uint32_t size,
                            const std::shared_ptr<const std::vector<uint8_t>>& expected,
                            std::unordered_set<uint64_t>* hashes,
                            const char* name) {
      if (pad_slot || request.width != size || request.height != size || !expected ||
          request.guest_base_size != size * size) return false;
      if (hashes->contains(hash)) return true;
      const auto difference = controller_schemes::FirstBc3BaseDifference(
          guest_bytes, size, request.tiled, uint32_t(request.endianness), *expected);
      const bool matches = difference == request.guest_base_size;
      const uint64_t trace_key = hash ^ (uint64_t(size) << 32);
      if (font_probe_logged_.size() < 32 && font_probe_logged_.insert(trace_key).second) {
        REXLOG_INFO("input_icons: {} font candidate {:016X} guest=0x{:08X} tiled={} "
                    "endian={} decoded={} first_diff={} match={}", name,
                    hash, request.guest_base_address, request.tiled,
                    uint32_t(request.endianness), difference.has_value(),
                    difference.value_or(0), matches);
      }
      if (matches) {
        hashes->insert(hash);
        REXLOG_INFO("input_icons: matched {} font atlas texture {:016X}", name, hash);
      }
      return matches;
    };
    const bool font = matches_font(ui::input_font::kRetailAtlasSize,
        retail_original, &font_hashes_, "retail");
    const bool private_font = matches_font(ui::input_font::kAtlasSize,
        private_original, &private_font_hashes_, "private");
    // The base-game texture must be a refresh candidate before any custom scheme is selected.
    // Otherwise a retail boot uploads it once and a later generation bump has nothing to evict.
    if (button || icons || pad_slot || font || private_font || calibration_slot >= 0)
      refresh_target = true;
    const auto& variant = font_variants_[static_cast<size_t>(active_family_)];
    const auto& calibration = using_touch_ && !touch_calibration_[0].empty()
        ? touch_calibration_ : variant.calibration;
    if (calibration_slot >= 0 && !calibration[calibration_slot % 2].empty()) {
      const auto& levels = calibration[calibration_slot % 2];
      if (request.mip_count > levels.size()) return false;
      host_levels.assign(levels.begin(), levels.begin() + request.mip_count);
      return true;
    }
    if (button && original_buttons_.empty() &&
        controller_schemes::UntileBc3Base(guest_data, request.guest_base_size,
            request.width, request.tiled, uint32_t(request.endianness), &original_buttons_)) {
      refresh_font_after_buttons_ = true;
    }
    if (private_font) {
      if (request.mip_count > variant.private_font.size()) return false;
      host_levels.assign(variant.private_font.begin(),
                          variant.private_font.begin() + request.mip_count);
      return true;
    }
    if (font) {
      const auto& chosen = variant.retail;
      if (request.mip_count > chosen.size()) return false;
      host_levels.assign(chosen.begin(), chosen.begin() + request.mip_count);
      return true;
    }
    const auto* scheme = registry_.Find(selected_);
    if (button) {
      if (buttons_.empty()) {
        const auto start = std::chrono::steady_clock::now();
        std::vector<uint8_t> original;
        if (!controller_schemes::UntileBc3Base(
                guest_data, request.guest_base_size, request.width,
                request.tiled, uint32_t(request.endianness), &original)) {
          REXLOG_WARN("controller_schemes: cannot compose original button sheet");
          return false;
        }
        if (scheme && !scheme->buttons.empty()) {
          if (!controller_schemes::ComposeButtons({original}, *scheme, &buttons_)) {
            REXLOG_WARN("controller_schemes: cannot compose selected button sheet");
            return false;
          }
        } else buttons_ = {std::move(original)};
        const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now() - start);
        REXLOG_INFO("controller_schemes: composed button sheet in {} us", elapsed.count());
      }
      if (request.mip_count > buttons_.size()) return false;
      if (active_family_ == input::icons::Family::kController &&
          (!scheme || scheme->buttons.empty())) return false;
      const Levels* chosen = &buttons_;
      if (active_family_ != input::icons::Family::kController) {
        const size_t family = static_cast<size_t>(active_family_);
        auto& header = header_buttons_[family];
        if (header.empty()) {
          controller_schemes::Scheme replacement;
          const auto& hints = hint_variants_[family];
          for (const auto [index, slot] :
               {std::pair<size_t, const char*>{kHeaderPreviousIcon, "left_trigger"},
                {kHeaderNextIcon, "right_trigger"}}) {
            if (index >= hints.size()) continue;
            const auto& icon = hints[index];
            if (icon.source.kind != profile::remap::SourceKind::kKey &&
                icon.source.kind != profile::remap::SourceKind::kMouse &&
                icon.art != input::icons::Art::kUnbound) continue;
            if (!icon.width || !icon.height ||
                icon.rgba.size() != size_t(icon.width) * icon.height * 4) continue;
            replacement.buttons.emplace(slot, controller_schemes::Image{
                icon.width, icon.height, icon.rgba});
          }
          if (!replacement.buttons.empty() &&
              !controller_schemes::ComposeButtons(buttons_, replacement, &header))
            REXLOG_WARN("controller_schemes: cannot compose header key hints");
        }
        if (!header.empty()) chosen = &header;
      }
      host_levels.assign(chosen->begin(), chosen->begin() + request.mip_count);
      if (logged_.insert(hash).second)
        REXLOG_INFO("controller_schemes: overrode button sheet ({} mip level(s))",
                    request.mip_count);
      return true;
    }
    if (!scheme) return false;
    if (pad_slot) {
      auto it = pads_.find(hash);
      if (it == pads_.end() || request.mip_count > it->second.size()) return false;
      host_levels.assign(it->second.begin(), it->second.begin() + request.mip_count);
      if (logged_.insert(hash).second)
        REXLOG_INFO("controller_schemes: overrode {} pad ({} mip level(s))", pad_slot,
                    request.mip_count);
      return true;
    }
    if (icons) {
      if (request.mip_count > icons_.size()) return false;
      host_levels.assign(icons_.begin(), icons_.begin() + request.mip_count);
      if (logged_.insert(hash).second)
        REXLOG_INFO("controller_schemes: overrode extra icons ({} mip level(s))",
                    request.mip_count);
      return true;
    }
    return false;
  }
 private:
  std::string_view AvailableLayout(const std::string& id) const {
    return registry_.Find(id) ? std::string_view(id) : "retail";
  }

  void QueueLayout(std::string_view layout, uint64_t* ticket) {
    pending_ = layout;
    pending_ticket_ = completion_.Request();
    if (ticket) *ticket = pending_ticket_;
    if (pending_ != requested_layout_) {
      requested_layout_ = pending_;
      input::last_device::SelectScheme(requested_layout_);
      REXLOG_INFO("button_schemes: active {}", requested_layout_);
    }
  }

  controller_schemes::Registry registry_;
  std::string selected_;
  std::vector<std::vector<uint8_t>> buttons_;
  std::array<Levels, 3> header_buttons_;
  std::vector<std::vector<uint8_t>> icons_;
  std::vector<input::icons::Icon> row_icons_;
  std::array<std::vector<input::icons::Icon>, 3> hint_variants_;
  std::array<input::icons::Icon, 3> calibration_icons_;
  std::array<FontVariant, 3> font_variants_;
  CalibrationLevels touch_calibration_;
  bool using_touch_ = false;
  std::vector<input::icons::Icon> pending_icons_;
  OverdriveIcons pending_loading_overdrive_;
  OverdriveIcons loading_overdrive_;
  std::atomic<uint32_t> loading_overdrive_ready_{0};
  std::array<std::vector<input::icons::Icon>, 3> pending_hints_;
  std::array<input::icons::Icon, 3> pending_calibration_;
  std::unordered_map<uint64_t, int> calibration_hashes_;
  std::vector<uint8_t> original_buttons_;
  std::string last_icon_signature_;
  std::string last_hint_signature_;
  input::icons::Family last_active_family_ = input::icons::Family::kController;
  input::icons::Family pending_active_family_ = input::icons::Family::kController;
  input::icons::Family active_family_ = input::icons::Family::kController;
  std::unordered_set<uint64_t> font_hashes_;
  std::unordered_set<uint64_t> private_font_hashes_;
  std::unordered_set<uint64_t> font_probe_logged_;
  bool has_pending_icons_ = false;
  bool has_pending_hints_ = false;
  bool pending_hint_content_changed_ = false;
  bool refresh_font_after_buttons_ = false;
  uint64_t font_revision_ = 0;
  uint64_t queued_font_revision_ = 0;
  uint64_t installed_font_revision_ = 0;
  Pads pads_;
  std::unordered_set<uint64_t> logged_;
  std::mutex pending_mutex_;
  std::string pending_;
  std::string requested_layout_ = "retail";
  uint64_t pending_ticket_ = 0;
  ControllerSchemeCompletion completion_;
  std::mutex worker_mutex_;
  std::condition_variable worker_cv_;
  std::optional<FontJob> pending_job_;
  std::optional<FontResult> completed_job_;
  std::jthread worker_;
};

std::shared_ptr<SchemeOverride> g_scheme_provider;
std::mutex g_layout_mutex;
bool g_automatic_layout = true;
bool g_manual_face_inversion = false;
std::string g_detected_layout = "retail";
rex::gpu::ITextureOverrides* g_override_service = nullptr;
rex::ScopeGuard g_override_registration;

bool RegisterProvider(std::shared_ptr<rex::gpu::ITextureOverrideProvider> provider) {
  if (!g_override_service) {
    REXLOG_ERROR("texture_override: graphics override service is unavailable");
    return false;
  }
  auto registered = g_override_service->RegisterProvider(std::move(provider));
  if (!registered) {
    REXLOG_ERROR("texture_override: provider registration failed: {}", registered.error().message);
    return false;
  }
  g_override_registration = std::move(*registered);
  return true;
}

std::vector<uint8_t> MakeMarkerLevel(uint32_t size, bool pad) {
  std::vector<uint8_t> rgba(std::size_t(size) * size * 4);
  if (pad) {
    for (std::size_t i = 0; i < rgba.size(); i += 4) {
      rgba[i] = 255;
      rgba[i + 1] = 0;
      rgba[i + 2] = 220;
      rgba[i + 3] = 255;
    }
  } else {
    // A conspicuous, original 6x6 pattern occupying each glyph cell. The
    // transparent background keeps the guest's normal glyph tinting visible.
    for (uint32_t y = 0; y < size; ++y) {
      for (uint32_t x = 0; x < size; ++x) {
        const uint32_t cell_x = x * 6 / size;
        const uint32_t cell_y = y * 6 / size;
        const uint32_t local_x = (x * 6) % size;
        const uint32_t local_y = (y * 6) % size;
        const bool stroke = local_x > size / 12 && local_x < size * 11 / 12 &&
            ((local_y > size / 12 && local_y < size / 6) ||
             (local_y > size * 2 / 5 && local_y < size / 2) ||
             (local_y > size * 5 / 6 && local_y < size * 11 / 12));
        const std::size_t i = (std::size_t(y) * size + x) * 4;
        rgba[i] = rgba[i + 1] = rgba[i + 2] = 255;
        rgba[i + 3] = stroke && ((cell_x + cell_y) % 2 == 0 || local_y < size / 6)
                          ? 255 : 0;
      }
    }
  }
  std::vector<uint8_t> blocks;
  EncodeDxt5(rgba.data(), size, size, &blocks);
  return blocks;
}

std::vector<std::vector<uint8_t>> MakeMarker(uint32_t size, bool pad) {
  std::vector<std::vector<uint8_t>> levels;
  for (; size; size >>= 1) levels.push_back(MakeMarkerLevel(size, pad));
  return levels;
}

class P1TextureOverride final : public rex::gpu::ITextureOverrideProvider {
 public:
  P1TextureOverride(std::optional<uint64_t> button_hash,
                    std::optional<uint64_t> pad_hash, std::filesystem::path switch_file)
      : button_hash_(button_hash), pad_hash_(pad_hash),
        switch_file_(std::move(switch_file)),
        button_blocks_(MakeMarker(512, false)), pad_blocks_(MakeMarker(1024, true)) {}

  bool Poll() override {
    if (switch_file_.empty()) return false;
    std::error_code error;
    const bool enabled = !std::filesystem::exists(switch_file_, error);
    if (error || enabled == markers_enabled_) return false;
    markers_enabled_ = enabled;
    REXLOG_INFO("texture_override: marker switch {}", enabled ? "on" : "off");
    return true;
  }

  bool GetOverride(const rex::gpu::TextureOverrideRequest& request,
                   std::span<const uint8_t> guest_bytes,
                   std::vector<std::vector<uint8_t>>& host_levels,
                   bool& refresh_target) override {
    const auto* guest_data = guest_bytes.data();
    const uint64_t hash = ContentHash(guest_data, request.guest_base_size);
    const uint64_t trace_key = hash ^ (uint64_t(request.width) << 32);
    if (seen_.insert(trace_key).second) {
      REXLOG_INFO("texture_override: candidate #{} {}x{} mips={} hash={:016X} guest=0x{:08X} bytes={} tiled={} endian={}",
                  seen_.size(), request.width, request.height, request.mip_count, hash,
                  request.guest_base_address, request.guest_base_size,
                  request.tiled, uint32_t(request.endianness));
    }
    const std::vector<std::vector<uint8_t>>* marker = nullptr;
    if (request.width == 512 && request.height == 512 &&
        button_hash_ && hash == *button_hash_) marker = &button_blocks_;
    if (request.width == 1024 && request.height == 1024 &&
        pad_hash_ && hash == *pad_hash_) marker = &pad_blocks_;
    refresh_target = marker != nullptr;
    if (!marker || !markers_enabled_ || request.mip_count > marker->size()) return false;
    host_levels.assign(marker->begin(), marker->begin() + request.mip_count);
    REXLOG_INFO("texture_override: replaced {}x{} mips={} hash={:016X}",
                request.width, request.height, request.mip_count, hash);
    return true;
  }

 private:
  std::optional<uint64_t> button_hash_;
  std::optional<uint64_t> pad_hash_;
  std::filesystem::path switch_file_;
  std::vector<std::vector<uint8_t>> button_blocks_;
  std::vector<std::vector<uint8_t>> pad_blocks_;
  std::unordered_set<uint64_t> seen_;
  bool markers_enabled_ = true;
};

}  // namespace

void ConfigureTextureOverrides(rex::gpu::ITextureOverrides* service) {
  if (g_override_service == service) return;
  ResetTextureOverrides();
  g_override_service = service;
}

void ResetTextureOverrides() {
  g_override_registration = {};
  std::atomic_store(&g_scheme_provider, std::shared_ptr<SchemeOverride>{});
  g_override_service = nullptr;
}

void InstallP1TextureOverride() {
  const char* trace = std::getenv("RB_BLITZ_P1_TRACE");
  const auto button = HashFromEnv("RB_BLITZ_P1_BUTTON_HASH");
  const auto pad = HashFromEnv("RB_BLITZ_P1_PAD_HASH");
  if ((!trace || std::string(trace) != "1") && !button && !pad) return;
  const char* switch_path = std::getenv("RB_BLITZ_P1_SWITCH_FILE");
  auto provider = std::make_shared<P1TextureOverride>(button, pad,
      switch_path ? std::filesystem::path(switch_path) : std::filesystem::path());
  if (!RegisterProvider(std::move(provider))) return;
  REXLOG_INFO("texture_override: P1 trace active (button={}, pad={}, switch={})",
              button.has_value(), pad.has_value(), switch_path ? switch_path : "none");
}

void InstallControllerSchemes(const std::filesystem::path& install_root,
                              const std::filesystem::path& user_root,
                              const std::function<void()>& pump_startup_window) {
  const auto started = std::chrono::steady_clock::now();
  REXLOG_INFO("controller_schemes: discovery begin install='{}' user='{}'",
              install_root.string(), user_root.string());
  auto observer = [&](const std::filesystem::path& folder, bool begin,
                      bool accepted, uint64_t elapsed_ms) {
    LogSchemeDiscovery(folder, begin, accepted, elapsed_ms);
    if (pump_startup_window) pump_startup_window();
  };
#if defined(RB_BLITZ_ANDROID)
  constexpr bool use_installed_index = true;
#else
  constexpr bool use_installed_index = false;
#endif
  auto registry = controller_schemes::Discover(install_root, user_root, DecodeSchemePngTimed,
                                               observer, use_installed_index);
  const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now() - started).count();
  REXLOG_INFO("controller_schemes: discovery end elapsed_ms={}", elapsed);
  REXLOG_INFO("controller_schemes: {}", registry.Summary());
  for (const auto& rejected : registry.rejected)
    REXLOG_WARN("controller_schemes: rejected '{}': {}", rejected.folder.string(), rejected.reason);
  for (const auto& shadowed : registry.shadowed)
    REXLOG_INFO("controller_schemes: {}", shadowed);
  for (const auto& [id, scheme] : registry.schemes)
    for (const auto& extra : scheme.extra_files)
      REXLOG_WARN("controller_schemes: '{}' ignores extra file '{}'", id,
                  extra.generic_string());
  std::vector<settings::Choice> choices{{"retail", "Xbox 360"}};
  for (const auto& [id, scheme] : registry.schemes)
    choices.push_back({id, scheme.name});
  settings::schema::SetControllerSchemes(std::move(choices));
  auto provider = std::make_shared<SchemeOverride>(std::move(registry));
  if (!RegisterProvider(provider)) return;
  input::last_device::SelectScheme("retail");
  std::atomic_store(&g_scheme_provider, std::move(provider));
  REXLOG_INFO("button_schemes: active retail (device controller)");
}

bool SelectControllerScheme(const std::string& id, uint64_t* ticket) {
  std::lock_guard lock(g_layout_mutex);
  const auto provider = std::atomic_load(&g_scheme_provider);
  if (!provider || !provider->Select(id, ticket)) return false;
  g_automatic_layout = false;
  input::SetFaceButtonInversion(g_manual_face_inversion);
  return true;
}

bool ConfigureControllerLayout(bool automatic, const std::string& manual_scheme, bool invert_manual,
                               uint64_t* ticket) {
  const auto detected = automatic ? DetectedControllerLayout(REX_INTERFACE(rex::hid::IInputSystem))
                                  : std::string_view{};
  std::lock_guard lock(g_layout_mutex);
  g_automatic_layout = automatic;
  g_manual_face_inversion = invert_manual;
  if (automatic) g_detected_layout = detected;
  const auto provider = std::atomic_load(&g_scheme_provider);
  if (provider) provider->ConfigureLayout(automatic ? g_detected_layout : manual_scheme, ticket);
  input::SetFaceButtonInversion(automatic ? profile::SwitchFaceOrder(g_detected_layout) : invert_manual);
  return provider != nullptr;
}

void SetManualFaceButtonInversion(bool invert) {
  std::lock_guard lock(g_layout_mutex);
  g_manual_face_inversion = invert;
  if (!g_automatic_layout) input::SetFaceButtonInversion(invert);
}

void RefreshAutomaticControllerLayout(rex::hid::IInputSystem* input) {
  {
    std::lock_guard lock(g_layout_mutex);
    if (!g_automatic_layout) return;
  }
  const auto detected = DetectedControllerLayout(input);
  std::lock_guard lock(g_layout_mutex);
  if (!g_automatic_layout || g_detected_layout == detected) return;
  g_detected_layout = detected;
  if (const auto provider = std::atomic_load(&g_scheme_provider))
    provider->ConfigureLayout(g_detected_layout, nullptr);
  input::SetFaceButtonInversion(profile::SwitchFaceOrder(detected));
}

std::optional<ControllerSchemeProgress> LatestAppliedControllerScheme() {
  const auto provider = std::atomic_load(&g_scheme_provider);
  return provider ? provider->LatestApplied() : std::nullopt;
}

void PublishInputIcons(std::string signature, std::vector<input::icons::Icon> icons) {
  if (const auto provider = std::atomic_load(&g_scheme_provider))
    provider->PublishIcons(std::move(signature), std::move(icons));
}
bool PublishLoadingOverdriveIcon(size_t index, const std::vector<uint8_t>& texture) {
  const auto provider = std::atomic_load(&g_scheme_provider);
  if (!provider || index >= loading::kOverdriveIcons.size()) return false;
  TextureEnvelope envelope;
  if (!ParseTextureEnvelope(texture.data(), texture.size(), &envelope, nullptr) ||
      envelope.width > 512 || envelope.height > 512) return false;
  auto icon = std::make_shared<input::icons::Icon>();
  if (!DecodePlatformTexture(texture.data(), texture.size(), true, &icon->rgba, &envelope, nullptr))
    return false;
  icon->art = input::icons::Art::kPackageImage;
  icon->width = envelope.width;
  icon->height = envelope.height;
  provider->PublishLoadingOverdrive(index, std::move(icon));
  return true;
}

bool LoadingOverdriveIconReady(size_t index) {
  const auto provider = std::atomic_load(&g_scheme_provider);
  return provider && provider->LoadingOverdriveReady(index);
}

void PublishHintIcons(std::string signature,
                      std::array<std::vector<input::icons::Icon>, 3> variants,
                      std::array<input::icons::Icon, 3> calibration,
                      input::icons::Family active_family) {
  if (const auto provider = std::atomic_load(&g_scheme_provider))
    provider->PublishHints(std::move(signature),
      std::move(variants), std::move(calibration), active_family);
}
bool InputIconsAvailable() {
  return std::atomic_load(&g_scheme_provider) != nullptr && ui::input_font::PrivateBc3() != nullptr;
}
const controller_schemes::Registry* ControllerSchemeRegistry() {
  const auto provider = std::atomic_load(&g_scheme_provider);
  return provider ? provider->Registry() : nullptr;
}

}  // namespace rb_blitz::assets
