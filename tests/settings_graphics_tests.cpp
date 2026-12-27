// SPDX-License-Identifier: GPL-2.0-only
// rb_blitz - ReXGlue Recompiled Project
//
// P4 host tests for the graphics capabilities and the graphics policy
// (src/settings/capabilities.{h,cpp}, src/settings/graphics_policy.{h,cpp}). No SDK, no boot,
// no GPU: the probe results are plain data, so every rule the plan asks P4 to prove is a
// value-in/value-out check here.
//
// The cases the parent-plan P4 prompt names, one by one:
//   4K -> 1080p (a smaller monitor)           TestReconcileResolution
//   CPU-count reduction                        TestLogicalProcessors
//   a backend that disappears                   TestReconcileRenderer
//   AA / filter limit changes                   TestReconcileAntiAliasing, TestReconcileFiltering
//   a renderer change inside an edit            TestRendererChangeInsideEdit
//   missing display enumeration                 TestSupportedResolutions, TestReconcileResolution
//   display removal / reconnection              TestDisplayReconnection
//   unknown hardware                            TestFirstRun (conservative), TestReconcileRenderer
//   first-run policy                            TestFirstRun
//   last-known-good recovery                    TestRecovery

#include "check.h"
#include <algorithm>

#include "settings/capabilities.h"
#include "settings/graphics_policy.h"
#include "settings/graphics_boot.h"
#include "loading/crash_dialog_state.h"
#include "settings/mobile_render_budget.h"
#include "settings/resolution_profiles.h"
#include "settings/portrait_render_target.h"
#include "settings/render_profile_resources.h"
#include "settings/schema.h"
#include "settings/service.h"

#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

using namespace rb_blitz::settings;
using namespace rb_blitz::test;

namespace fs = std::filesystem;

// --- small builders -----------------------------------------------------------------------

Value ResolutionV(int32_t width, int32_t height) {
  Value out;
  out.kind = ValueKind::kResolution;
  out.width = width;
  out.height = height;
  return out;
}

Value EnumV(std::string token) {
  Value out;
  out.kind = ValueKind::kEnum;
  out.text = std::move(token);
  return out;
}

bool IsSize(const DisplayMode& mode, int32_t width, int32_t height) {
  return mode.width == width && mode.height == height;
}

std::string SizesToString(const std::vector<DisplayMode>& sizes) {
  std::string out;
  for (const DisplayMode& size : sizes) {
    if (!out.empty()) {
      out += ",";
    }
    out += DisplayModeToken(size);
  }
  return out;
}

bool IsRes(const Value& value, int32_t width, int32_t height) {
  return value.kind == ValueKind::kResolution && value.width == width && value.height == height;
}

bool IsToken(const Value& value, const char* token) {
  return (value.kind == ValueKind::kEnum || value.kind == ValueKind::kString) &&
         value.text == token;
}

// A renderer as a measured device reports it: verified native AA and a filtering ceiling.
RendererProbe GoodRenderer(std::string token, bool active, std::string native_aa = "2x MSAA",
                           int32_t ceiling = 5) {
  RendererProbe probe;
  probe.token = std::move(token);
  probe.built = true;
  probe.detected = true;
  probe.usable = true;
  probe.active = active;
  probe.native_aa_label = std::move(native_aa);
  probe.filtering_ceiling = ceiling;
  return probe;
}

// A machine whose only backend is d3d12 and whose primary display is `width x height`.
CapabilitySnapshot Machine(int32_t width, int32_t height, bool enumeration = true) {
  CapabilityInputs inputs;
  inputs.display_enumeration_available = enumeration;
  inputs.primary_display_id = "PRIMARY";
  inputs.primary_display_size = {width, height};
  if (enumeration) {
    inputs.display_modes = {{width, height}};
  }
  inputs.render_path.base_sizes = {{1280, 720}, {1920, 1080}};
  inputs.renderers.push_back(GoodRenderer("d3d12", true));
  return BuildCapabilitySnapshot(inputs);
}

const Descriptor* Find(const std::vector<Descriptor>& descriptors, SettingId id) {
  for (const Descriptor& descriptor : descriptors) {
    if (descriptor.id == id) {
      return &descriptor;
    }
  }
  return nullptr;
}

// --- capabilities -------------------------------------------------------------------------

void TestRenderPathSizes() {
  BeginCase("capabilities: producible sizes are base x scale, deduped and ordered");

  RenderPathLimits plain;
  plain.base_sizes = {{1280, 720}};
  const std::vector<DisplayMode> plain_sizes = RenderPathSizes(plain);
  CHECK_EQ(plain_sizes.size(), 3u);
  CHECK_TRUE(IsSize(plain_sizes[0], 3840, 2160));
  CHECK_TRUE(IsSize(plain_sizes[1], 2560, 1440));
  CHECK_TRUE(IsSize(plain_sizes[2], 1280, 720));

  // The Variant B guest height adds the real 1920x1080; 3840x2160 is 1280x720*3 and
  // 1920x1080*2 at once, so it appears once, and 1920x1080*3 is above the offer ceiling.
  RenderPathLimits with_1080;
  with_1080.base_sizes = {{1280, 720}, {1920, 1080}};
  CHECK_TRUE(SizesToString(RenderPathSizes(with_1080)) ==
             "3840x2160,2560x1440,1920x1080,1280x720");

  // A scale below 1 produces nothing; the offer ceiling trims the top.
  RenderPathLimits tiny;
  tiny.base_sizes = {{1280, 720}};
  tiny.scales = {0, 1};
  tiny.offer_ceiling = {1280, 720};
  const std::vector<DisplayMode> tiny_sizes = RenderPathSizes(tiny);
  CHECK_EQ(tiny_sizes.size(), 1u);
  CHECK_TRUE(IsSize(tiny_sizes[0], 1280, 720));
}

void TestSupportedResolutions() {
  BeginCase("capabilities: the offer set is the producible set trimmed to the primary display");

  RenderPathLimits limits;
  limits.base_sizes = {{1280, 720}, {1920, 1080}};

  const std::vector<DisplayMode> on_1080 =
      SupportedResolutions(limits, {{1920, 1080}, {1280, 720}}, true, {1920, 1080});
  CHECK_TRUE(SizesToString(on_1080) == "1920x1080,1280x720");

  const std::vector<DisplayMode> on_4k =
      SupportedResolutions(limits, {{3840, 2160}, {1920, 1080}}, true, {3840, 2160});
  CHECK_EQ(on_4k.size(), 4u);

  // Missing enumeration (rule 3): every producible size stays on offer.
  CHECK_EQ(SupportedResolutions(limits, {}, false, {}).size(), 4u);

  // A named primary with no explicit size falls back to the largest enumerated mode.
  CHECK_TRUE(SizesToString(SupportedResolutions(limits, {{2560, 1440}, {1920, 1080}}, true, {})) ==
             "2560x1440,1920x1080,1280x720");

  // A display smaller than everything producible still gets the smallest producible size.
  const std::vector<DisplayMode> too_small =
      SupportedResolutions(limits, {{320, 240}}, true, {320, 240});
  CHECK_EQ(too_small.size(), 1u);
  CHECK_TRUE(IsSize(too_small[0], 1280, 720));
}

void TestAutoResolutionBounds() {
  BeginCase("resolution: Auto follows the native display; manual choices are 16:9 presets");
  const RenderPathLimits limits = TitleRenderPath();
  CHECK_TRUE(PlanGuestScreen(limits, {960, 540}).supported);
  CHECK_FALSE(PlanGuestScreen(limits, {854, 480}).supported);
  CHECK_FALSE(PlanGuestScreen(limits, {1280, 800}).supported);
  for (const DisplayMode size : {DisplayMode{720, 540}, DisplayMode{800, 600},
                                 DisplayMode{960, 720}, DisplayMode{1440, 1080},
                                 DisplayMode{1600, 1200}, DisplayMode{1920, 1440},
                                 DisplayMode{2880, 2160}}) {
    const GuestScreenPlan plan = PlanGuestScreen(limits, size);
    CHECK_TRUE(plan.supported);
    CHECK_EQ(plan.guest_size.width * plan.draw_scale, size.width);
    CHECK_EQ(plan.guest_size.height * plan.draw_scale, size.height);
  }
  CHECK_FALSE(PlanGuestScreen(limits, {1024, 768}).supported);
  CHECK_FALSE(PlanGuestScreen(limits, {1280, 960}).supported);
  CHECK_FALSE(PlanGuestScreen(limits, {3840, 1600}).supported);
  CHECK_FALSE(PlanGuestScreen(limits, {3440, 1440}).supported);
  CHECK_TRUE(PlanGuestScreen(limits, {3456, 1440}).supported);
  CHECK_TRUE(PlanGuestScreen(limits, {3840, 1080}).supported);
  CHECK_FALSE(PlanGuestScreen(limits, {5120, 1440}).supported);
  CHECK_FALSE(PlanGuestScreen(limits, {5120, 2160}).supported);
  CHECK_FALSE(PlanGuestScreen(limits, {7680, 2160}).supported);
  CHECK_FALSE(PlanGuestScreen(limits, {7681, 2160}).supported);
  CHECK_FALSE(PlanGuestScreen(limits, {7680, 2400}).supported);
  const RenderPathLimits probe = DiagnosticTitleRenderPath();
  CHECK_TRUE(PlanGuestScreen(probe, {1024, 768}).supported);
  for (const DisplayMode candidate : {DisplayMode{3840, 1600}, DisplayMode{3440, 1440},
                                      DisplayMode{5120, 1440}, DisplayMode{5120, 2160},
                                      DisplayMode{7680, 2160}})
    CHECK_TRUE(PlanGuestScreen(probe, candidate).supported);

  auto native_caps = [&](DisplayMode desktop) {
    CapabilityInputs inputs;
    inputs.display_enumeration_available = true;
    inputs.primary_display_size = desktop;
    inputs.display_modes = {desktop};
    inputs.render_path = limits;
    return BuildCapabilitySnapshot(inputs);
  };
  GraphicsReconciler policy;
  {
    const CapabilitySnapshot caps = native_caps({3840, 1600});
    CHECK_FALSE(IsSupportedResolution(caps, {3840, 1600}));
    const auto descriptors = schema::BuildDescriptors(caps);
    const Descriptor* resolution = Find(descriptors, SettingId::kResolution);
    CHECK_TRUE(resolution != nullptr);
    CHECK_TRUE(IsRes(policy.Reconcile(SettingId::kResolution, *resolution,
                                    ResolutionV(0, 0), caps).effective, 3456, 1440));
  }
  {
    const CapabilitySnapshot caps = native_caps({1024, 768});
    CHECK_FALSE(IsSupportedResolution(caps, {1024, 768}));
    const auto descriptors = schema::BuildDescriptors(caps);
    const Descriptor* resolution = Find(descriptors, SettingId::kResolution);
    CHECK_TRUE(resolution != nullptr);
    CHECK_TRUE(IsRes(policy.Reconcile(SettingId::kResolution, *resolution,
                                    ResolutionV(0, 0), caps).effective, 960, 720));
  }
  for (const DisplayMode desktop : {DisplayMode{800, 600}, DisplayMode{960, 720},
                                    DisplayMode{1440, 1080}, DisplayMode{1600, 1200},
                                    DisplayMode{1920, 1440}, DisplayMode{2880, 2160}}) {
    const CapabilitySnapshot caps = native_caps(desktop);
    CHECK_TRUE(IsSupportedResolution(caps, desktop));
    const auto descriptors = schema::BuildDescriptors(caps);
    const Descriptor* resolution = Find(descriptors, SettingId::kResolution);
    CHECK_TRUE(resolution != nullptr);
    for (const Choice& choice : resolution->choices)
      CHECK_FALSE(choice.token == DisplayModeToken(desktop));
    CHECK_TRUE(IsRes(policy.Reconcile(SettingId::kResolution, *resolution,
                                    ResolutionV(0, 0), caps).effective,
                     desktop.width, desktop.height));
    CHECK_FALSE(policy.Validate(SettingId::kResolution, *resolution,
                                ResolutionV(desktop.width, desktop.height), caps).ok);
  }
  for (const DisplayMode desktop : {DisplayMode{2560, 1080}, DisplayMode{3456, 1440},
                                    DisplayMode{3840, 1080}}) {
    const CapabilitySnapshot caps = native_caps(desktop);
    CHECK_TRUE(IsSupportedResolution(caps, desktop));
    const auto descriptors = schema::BuildDescriptors(caps);
    const Descriptor* resolution = Find(descriptors, SettingId::kResolution);
    CHECK_TRUE(resolution != nullptr);
    for (const Choice& choice : resolution->choices)
      CHECK_FALSE(choice.token == DisplayModeToken(desktop));
    CHECK_TRUE(IsRes(policy.Reconcile(SettingId::kResolution, *resolution,
                                    ResolutionV(0, 0), caps).effective,
                     desktop.width, desktop.height));
    CHECK_FALSE(policy.Validate(SettingId::kResolution, *resolution,
                                ResolutionV(desktop.width, desktop.height), caps).ok);
    CHECK_TRUE(IsAutoResolution(ResolutionPreferenceForBoot(
        caps, ResolutionV(desktop.width, desktop.height))));
  }
}

void TestBuildSnapshot() {
  BeginCase("capabilities: an unusable backend is never published as usable");

  CapabilityInputs inputs;
  inputs.logical_processors = 0;  // a bad probe floors at 1, never zero
  inputs.display_enumeration_available = true;
  inputs.primary_display_id = "PRIMARY";
  inputs.primary_display_size = {1920, 1080};
  inputs.display_modes = {{1920, 1080}, {1920, 1080}, {960, 540}};
  inputs.render_path.base_sizes = {{1280, 720}, {1920, 1080}};

  RendererProbe unbuilt;
  unbuilt.token = "vulkan";
  unbuilt.detected = true;  // the Vulkan loader exists on this machine
  inputs.renderers.push_back(unbuilt);
  RendererProbe absent;
  absent.token = "glide";  // neither built nor present: not published at all
  inputs.renderers.push_back(absent);
  inputs.renderers.push_back(GoodRenderer("d3d12", /*active=*/true));

  const CapabilitySnapshot caps = BuildCapabilitySnapshot(inputs);
  CHECK_EQ(caps.logical_processors, 1u);
  CHECK_EQ(caps.display_modes.size(), 2u);
  CHECK_TRUE(IsSize(caps.display_modes[0], 1920, 1080));
  CHECK_EQ(caps.renderers.size(), 2u);
  CHECK_TRUE(FindRenderer(caps, "glide") == nullptr);
  const RendererCapability* vulkan = FindRenderer(caps, "vulkan");
  CHECK_TRUE(vulkan != nullptr && vulkan->detected);
  CHECK_FALSE(vulkan->usable);  // "the loader exists" is not "it works"
  const RendererCapability* d3d12 = FindRenderer(caps, "d3d12");
  CHECK_TRUE(d3d12 != nullptr && d3d12->usable && d3d12->active);
  CHECK_TRUE(ActiveRenderer(caps) == d3d12);
  CHECK_TRUE(SizesToString(caps.supported_resolutions) == "1920x1080,1280x720");
  CHECK_TRUE(IsSupportedResolution(caps, {1920, 1080}));
  CHECK_FALSE(IsSupportedResolution(caps, {2560, 1440}));

  // The chosen renderer is the named one when it is usable, otherwise the active one. With
  // two usable renderers and neither marked active, the query refuses to guess.
  CapabilityInputs ambiguous_inputs;
  ambiguous_inputs.renderers.push_back(GoodRenderer("d3d12", false));
  ambiguous_inputs.renderers.push_back(GoodRenderer("vulkan", false));
  const CapabilitySnapshot ambiguous = BuildCapabilitySnapshot(ambiguous_inputs);
  CHECK_TRUE(ActiveRenderer(ambiguous) == nullptr);
  CHECK_TRUE(PolicyRenderer(ambiguous, "vulkan") == "vulkan");
}

void TestLogicalProcessors() {
  BeginCase("capabilities: a reduced CPU count is published truthfully");

  CapabilityInputs before;
  before.logical_processors = 8;
  CHECK_EQ(BuildCapabilitySnapshot(before).logical_processors, 8u);

  CapabilityInputs after;
  after.logical_processors = 4;
  CHECK_EQ(BuildCapabilitySnapshot(after).logical_processors, 4u);
}

void TestDisplayReconnection() {
  BeginCase("capabilities: a detached display narrows nothing; a reattached one narrows again");

  RenderPathLimits limits;
  limits.base_sizes = {{1280, 720}, {1920, 1080}};

  CapabilityInputs gone;
  gone.display_enumeration_available = false;
  gone.render_path = limits;
  CHECK_EQ(BuildCapabilitySnapshot(gone).supported_resolutions.size(), 4u);

  CapabilityInputs back;
  back.display_enumeration_available = true;
  back.primary_display_size = {1920, 1080};
  back.display_modes = {{1920, 1080}};
  back.render_path = limits;
  const CapabilitySnapshot reattached = BuildCapabilitySnapshot(back);
  CHECK_TRUE(SizesToString(reattached.supported_resolutions) == "1920x1080,1280x720");
  CHECK_TRUE(IsSize(LargestSupportedFitting(reattached), 1920, 1080));

  CapabilityInputs big;
  big.display_enumeration_available = true;
  big.primary_display_size = {3840, 2160};
  big.render_path = limits;
  CHECK_TRUE(IsSize(LargestSupportedFitting(BuildCapabilitySnapshot(big)), 3840, 2160));
}

// --- the reconciler ------------------------------------------------------------------------

void TestReconcileResolution() {
  BeginCase("policy: 4K on a monitor that is now 1080p is corrected, and the request is kept");

  const CapabilitySnapshot caps = Machine(1920, 1080);
  const std::vector<Descriptor> descriptors = schema::BuildDescriptors(caps);
  const Descriptor* resolution = Find(descriptors, SettingId::kResolution);
  CHECK_TRUE(resolution != nullptr);

  GraphicsReconciler reconciler;
  const Reconciliation corrected =
      reconciler.Reconcile(SettingId::kResolution, *resolution, ResolutionV(3840, 2160), caps);
  CHECK_TRUE(corrected.ok);
  CHECK_TRUE(corrected.corrected);
  CHECK_TRUE(IsRes(corrected.effective, 1920, 1080));
  CHECK_TRUE(corrected.correction_reason_key == kGraphicsCorrectedForDisplay);

  // A valid manual choice is never re-optimized, at any size in the offer set.
  const Reconciliation kept =
      reconciler.Reconcile(SettingId::kResolution, *resolution, ResolutionV(1280, 720), caps);
  CHECK_FALSE(kept.corrected);
  CHECK_TRUE(IsRes(kept.effective, 1280, 720));

  // A size the render path cannot produce at all (not merely too big) is a different reason.
  const Reconciliation unsupported =
      reconciler.Reconcile(SettingId::kResolution, *resolution, ResolutionV(1600, 900), caps);
  CHECK_TRUE(unsupported.corrected);
  CHECK_TRUE(unsupported.correction_reason_key == kGraphicsCorrectedUnsupported);
  CHECK_TRUE(IsRes(unsupported.effective, 1920, 1080));

  // Missing enumeration: the same 4K request is left alone, because a failed monitor query
  // is not evidence that 4K is unsupported (contracts §5.2).
  const CapabilitySnapshot blind = Machine(0, 0, /*enumeration=*/false);
  const std::vector<Descriptor> blind_descriptors = schema::BuildDescriptors(blind);
  const Descriptor* blind_resolution = Find(blind_descriptors, SettingId::kResolution);
  const Reconciliation kept_blind = reconciler.Reconcile(SettingId::kResolution, *blind_resolution,
                                                        ResolutionV(3840, 2160), blind);
  CHECK_FALSE(kept_blind.corrected);
  CHECK_TRUE(IsRes(kept_blind.effective, 3840, 2160));

  // The validation side: an unsupported size cannot be selected in the first place.
  CHECK_FALSE(
      reconciler.Validate(SettingId::kResolution, *resolution, ResolutionV(3840, 2160), caps).ok);
  CHECK_TRUE(
      reconciler.Validate(SettingId::kResolution, *resolution, ResolutionV(1920, 1080), caps).ok);
}

void TestReconcileRenderer() {
  BeginCase("policy: a backend that disappears is corrected to the one that works");

  CapabilityInputs inputs;
  inputs.display_enumeration_available = true;
  inputs.primary_display_size = {1920, 1080};
  inputs.render_path.base_sizes = {{1280, 720}, {1920, 1080}};
  // Vulkan is built and its loader is present, but this machine's driver never initialized.
  RendererProbe vulkan;
  vulkan.token = "vulkan";
  vulkan.built = true;
  vulkan.detected = true;
  vulkan.usable = false;
  vulkan.note = "vkCreateInstance failed";
  inputs.renderers.push_back(vulkan);
  inputs.renderers.push_back(GoodRenderer("d3d12", /*active=*/true));

  const CapabilitySnapshot caps = BuildCapabilitySnapshot(inputs);
  const std::vector<Descriptor> descriptors = schema::BuildDescriptors(caps);
  const Descriptor* renderer = Find(descriptors, SettingId::kRenderer);
  CHECK_TRUE(renderer != nullptr);

  GraphicsReconciler reconciler;
  const Reconciliation corrected =
      reconciler.Reconcile(SettingId::kRenderer, *renderer, EnumV("vulkan"), caps);
  CHECK_TRUE(corrected.corrected);
  CHECK_TRUE(IsToken(corrected.effective, "d3d12"));
  CHECK_TRUE(corrected.correction_reason_key == kGraphicsCorrectedRenderer);

  // A usable renderer is kept untouched.
  CHECK_FALSE(reconciler.Reconcile(SettingId::kRenderer, *renderer, EnumV("d3d12"), caps).corrected);
  // It need not be active yet: the saved choice drives the next boot.
  auto both = caps;
  both.renderers[0].usable = true;
  const auto both_descriptors = schema::BuildDescriptors(both);
  const auto* both_renderer = Find(both_descriptors, SettingId::kRenderer);
  CHECK_TRUE(schema::LabelForToken(*both_renderer, "vulkan") == "Vulkan");
#if defined(_WIN32)
  CHECK_TRUE(schema::LabelForToken(*both_renderer, "d3d12") == "D3D12");
#else
  CHECK_TRUE(std::none_of(both_renderer->choices.begin(), both_renderer->choices.end(),
      [](const auto& choice) { return choice.token == "d3d12"; }));
#endif
  const auto selected = reconciler.Reconcile(SettingId::kRenderer, *renderer, EnumV("vulkan"), both);
  CHECK_FALSE(selected.corrected);
  CHECK_TRUE(IsToken(selected.effective, "vulkan"));
  // ... and the unusable one cannot be selected (it is not in the row's own choice set).
  CHECK_FALSE(reconciler.Validate(SettingId::kRenderer, *renderer, EnumV("vulkan"), caps).ok);

  // Unknown hardware: nothing usable at all. The reconciler must not invent a backend; the
  // service falls back to the row's compiled default when reconciliation reports failure.
  CapabilitySnapshot none;
  const std::vector<Descriptor> none_descriptors = schema::BuildDescriptors(none);
  const Descriptor* none_renderer = Find(none_descriptors, SettingId::kRenderer);
  const Reconciliation no_renderer =
      reconciler.Reconcile(SettingId::kRenderer, *none_renderer, EnumV("vulkan"), none);
  CHECK_FALSE(no_renderer.corrected);  // nothing proved, nothing changed
  CHECK_TRUE(IsToken(no_renderer.effective, "vulkan"));
}

void TestReconcileAntiAliasing() {
  BeginCase("policy: AA is one enum and an unverified native path is not offered");

  const CapabilitySnapshot caps = Machine(1920, 1080);  // d3d12 with a verified label
  const std::vector<Descriptor> descriptors = schema::BuildDescriptors(caps);
  const Descriptor* aa = Find(descriptors, SettingId::kAntiAliasing);
  GraphicsReconciler reconciler;

  CHECK_TRUE(reconciler.Validate(SettingId::kAntiAliasing, *aa, EnumV("native"), caps).ok);
  const std::vector<std::string> all = AntiAliasingTokens(caps, "d3d12");
  CHECK_EQ(all.size(), 4u);
  CHECK_TRUE(all[0] == "none" && all[1] == "native" && all[2] == "fxaa" && all[3] == "fxaa_extreme");

  // A renderer with no verified sample semantics does not offer `native`; a stored native
  // request degrades deterministically to the other AA mechanism, and the UI is told why.
  CapabilityInputs inputs;
  inputs.display_enumeration_available = true;
  inputs.primary_display_size = {1920, 1080};
  inputs.render_path.base_sizes = {{1280, 720}, {1920, 1080}};
  inputs.renderers.push_back(GoodRenderer("d3d12", true, /*native_aa=*/"", /*ceiling=*/3));
  const CapabilitySnapshot unverified = BuildCapabilitySnapshot(inputs);
  const std::vector<Descriptor> unverified_descriptors = schema::BuildDescriptors(unverified);
  const Descriptor* unverified_aa = Find(unverified_descriptors, SettingId::kAntiAliasing);
  const std::vector<std::string> tokens = AntiAliasingTokens(unverified, "d3d12");
  CHECK_EQ(tokens.size(), 3u);
  CHECK_TRUE(tokens[0] == "none" && tokens[1] == "fxaa" && tokens[2] == "fxaa_extreme");
  const Reconciliation degraded =
      reconciler.Reconcile(SettingId::kAntiAliasing, *unverified_aa, EnumV("native"), unverified);
  CHECK_TRUE(degraded.corrected);
  CHECK_TRUE(IsToken(degraded.effective, "fxaa"));
  CHECK_TRUE(degraded.correction_reason_key == kGraphicsCorrectedAntiAliasing);
  CHECK_FALSE(
      reconciler.Validate(SettingId::kAntiAliasing, *unverified_aa, EnumV("native"), unverified).ok);
  // FXAA needs no verified sample count, so it stays valid either way.
  CHECK_TRUE(
      reconciler.Validate(SettingId::kAntiAliasing, *unverified_aa, EnumV("fxaa"), unverified).ok);
}

void TestReconcileFiltering() {
  BeginCase("policy: filtering is capped by the device ceiling, never clamped by index");

  CapabilityInputs inputs;
  inputs.display_enumeration_available = true;
  inputs.primary_display_size = {1920, 1080};
  inputs.render_path.base_sizes = {{1280, 720}, {1920, 1080}};
  // A device whose highest eligible step is 4x (value 3).
  inputs.renderers.push_back(GoodRenderer("d3d12", true, "2x MSAA", /*ceiling=*/3));
  const CapabilitySnapshot caps = BuildCapabilitySnapshot(inputs);
  const std::vector<Descriptor> descriptors = schema::BuildDescriptors(caps);
  const Descriptor* filtering = Find(descriptors, SettingId::kFiltering);
  GraphicsReconciler reconciler;

  const std::vector<std::string> tokens = FilteringTokens(caps, "d3d12");
  CHECK_EQ(tokens.size(), 5u);  // native, none, 1x, 2x, 4x
  CHECK_TRUE(tokens[0] == "native" && tokens[1] == "none" && tokens[2] == "1x" &&
             tokens[3] == "2x" && tokens[4] == "4x");

  const Reconciliation capped =
      reconciler.Reconcile(SettingId::kFiltering, *filtering, EnumV("16x"), caps);
  CHECK_TRUE(capped.corrected);
  CHECK_TRUE(IsToken(capped.effective, "4x"));  // the highest step the device proved
  CHECK_TRUE(capped.correction_reason_key == kGraphicsCorrectedFiltering);
  CHECK_FALSE(reconciler.Validate(SettingId::kFiltering, *filtering, EnumV("16x"), caps).ok);
  CHECK_TRUE(reconciler.Validate(SettingId::kFiltering, *filtering, EnumV("4x"), caps).ok);

  // A shorter request is never raised - only lowered to what the device can do.
  CHECK_FALSE(
      reconciler.Reconcile(SettingId::kFiltering, *filtering, EnumV("2x"), caps).corrected);

  // A device with no explicit-step information offers only native/none; a stored explicit
  // step falls back to native rather than to an arbitrary index.
  CapabilityInputs unknown;
  unknown.display_enumeration_available = true;
  unknown.primary_display_size = {1920, 1080};
  unknown.render_path.base_sizes = {{1280, 720}, {1920, 1080}};
  unknown.renderers.push_back(GoodRenderer("d3d12", true, "2x MSAA", /*ceiling=*/0));
  const CapabilitySnapshot bare = BuildCapabilitySnapshot(unknown);
  const std::vector<Descriptor> bare_descriptors = schema::BuildDescriptors(bare);
  const Descriptor* bare_filtering = Find(bare_descriptors, SettingId::kFiltering);
  const Reconciliation to_native =
      reconciler.Reconcile(SettingId::kFiltering, *bare_filtering, EnumV("8x"), bare);
  CHECK_TRUE(to_native.corrected);
  CHECK_TRUE(IsToken(to_native.effective, "native"));
}

void TestRendererChangeInsideEdit() {
  BeginCase("policy: a renderer change revalidates AA and filtering for the new backend");

  // d3d12 proved native AA and 16x filtering; the other backend proved neither.
  CapabilityInputs inputs;
  inputs.display_enumeration_available = true;
  inputs.primary_display_size = {1920, 1080};
  inputs.render_path.base_sizes = {{1280, 720}, {1920, 1080}};
  inputs.renderers.push_back(GoodRenderer("d3d12", true, "2x MSAA", /*ceiling=*/5));
  inputs.renderers.push_back(GoodRenderer("vulkan", false, /*native_aa=*/"", /*ceiling=*/0));
  const CapabilitySnapshot caps = BuildCapabilitySnapshot(inputs);
  const std::vector<Descriptor> descriptors = schema::BuildDescriptors(caps);
  const Descriptor* aa = Find(descriptors, SettingId::kAntiAliasing);
  const Descriptor* filtering = Find(descriptors, SettingId::kFiltering);
  GraphicsReconciler reconciler;

  // An acceptance that was valid for the *old* renderer is refused for the new one, rather
  // than being clamped by index (contracts §6.3).
  CHECK_TRUE(reconciler
                 .ValidateForRenderer(SettingId::kAntiAliasing, *aa, EnumV("native"), caps, "d3d12")
                 .ok);
  CHECK_FALSE(reconciler
                  .ValidateForRenderer(SettingId::kAntiAliasing, *aa, EnumV("native"), caps,
                                       "vulkan")
                  .ok);
  CHECK_TRUE(reconciler
                 .ValidateForRenderer(SettingId::kFiltering, *filtering, EnumV("16x"), caps, "d3d12")
                 .ok);
  CHECK_FALSE(reconciler
                  .ValidateForRenderer(SettingId::kFiltering, *filtering, EnumV("16x"), caps,
                                       "vulkan")
                  .ok);
  // Resolution is backend-independent and stays valid for both.
  const Descriptor* resolution = Find(descriptors, SettingId::kResolution);
  CHECK_TRUE(reconciler
                 .ValidateForRenderer(SettingId::kResolution, *resolution, ResolutionV(1920, 1080),
                                      caps, "vulkan")
                 .ok);
}

// --- the render path's guest-size plan -------------------------------------------------------

void TestGuestScreenPlan() {
  BeginCase("policy: a render size plans back to (guest size, draw scale) exactly");
  const auto production = PlanGuestScreen(TitleRenderPath(), {1920, 1080});
  CHECK_TRUE(production.supported);
  CHECK_TRUE(IsSize(production.guest_size, 960, 540));
  CHECK_EQ(production.draw_scale, 2);

  RenderPathLimits limits;
  limits.base_sizes = {{1280, 720}, {1920, 1080}};
  limits.scales = {1, 2, 3};

  // The title's own size, the exact 1080p, and the two integer multiples. 3840x2160 plans as
  // 1080p x 2 rather than 720p x 3: the larger guest layout is the clearer one and both are
  // exact.
  const GuestScreenPlan native = PlanGuestScreen(limits, {1280, 720});
  CHECK_TRUE(native.supported);
  CHECK_TRUE(IsSize(native.guest_size, 1280, 720));
  CHECK_EQ(native.draw_scale, 1);

  const GuestScreenPlan exact_1080 = PlanGuestScreen(limits, {1920, 1080});
  CHECK_TRUE(exact_1080.supported);
  CHECK_TRUE(IsSize(exact_1080.guest_size, 1920, 1080));
  CHECK_EQ(exact_1080.draw_scale, 1);

  const GuestScreenPlan qhd = PlanGuestScreen(limits, {2560, 1440});
  CHECK_TRUE(qhd.supported);
  CHECK_TRUE(IsSize(qhd.guest_size, 1280, 720));
  CHECK_EQ(qhd.draw_scale, 2);

  const GuestScreenPlan uhd = PlanGuestScreen(limits, {3840, 2160});
  CHECK_TRUE(uhd.supported);
  CHECK_TRUE(IsSize(uhd.guest_size, 1920, 1080));
  CHECK_EQ(uhd.draw_scale, 2);

  // A size the render path cannot produce is not planned; the caller must not apply it.
  CHECK_FALSE(PlanGuestScreen(limits, {1600, 900}).supported);
  CHECK_TRUE(PlanGuestScreen(limits, {2880, 1620}).supported);  // 960x540 at 3x

  // Every offered size plans back to exactly itself - the two directions agree.
  for (const DisplayMode& size : RenderPathSizes(limits)) {
    const GuestScreenPlan plan = PlanGuestScreen(limits, size);
    CHECK_TRUE(plan.supported);
    CHECK_TRUE(plan.guest_size.width * plan.draw_scale == size.width);
    CHECK_TRUE(plan.guest_size.height * plan.draw_scale == size.height);
  }

  // Without the 1080 guest height (Variant B not compiled) the only 1080p available would be
  // the half-resolution experiment, which is not offered - so 1080p does not plan at all.
  RenderPathLimits variant_a_only;
  variant_a_only.base_sizes = {{1280, 720}};
  variant_a_only.scales = {1, 2};
  CHECK_TRUE(PlanGuestScreen(variant_a_only, {1920, 1080}).supported);  // bounded 540p layout
  CHECK_TRUE(PlanGuestScreen(variant_a_only, {2560, 1440}).supported);
}

// --- first run and recovery -----------------------------------------------------------------

void TestFirstRun() {
  BeginCase("policy: Auto follows the display at boot, without a benchmark");

  auto measured_1080 = Machine(1920, 1080);
  measured_1080.verified_sustainable_resolution = {1920, 1080};
  const GraphicsRecommendation on_1080 = RecommendGraphics(measured_1080);
  CHECK_TRUE(on_1080.applicable);
  CHECK_FALSE(on_1080.conservative);
  CHECK_TRUE(IsAutoResolution(on_1080.resolution));
  CHECK_TRUE(IsToken(on_1080.renderer, "d3d12"));
  CHECK_TRUE(IsToken(on_1080.anti_aliasing, "native"));  // the device verified it
  CHECK_TRUE(IsToken(on_1080.filtering, "native"));      // never imposed on a first run
  CHECK_TRUE(on_1080.reason_key == "settings.graphics.automatic_display");

  auto measured_4k = Machine(3840, 2160);
  CHECK_TRUE(IsAutoResolution(RecommendGraphics(measured_4k).resolution));
  measured_4k.verified_sustainable_resolution = {3840, 2160};
  const GraphicsRecommendation on_4k = RecommendGraphics(measured_4k);
  CHECK_TRUE(IsAutoResolution(on_4k.resolution));
  GraphicsReconciler policy;
  const auto* row = schema::FindRow(SettingId::kResolution);
  CHECK_TRUE(IsRes(policy.Reconcile(SettingId::kResolution, row->descriptor,
      on_1080.resolution, measured_1080).effective, 1920, 1080));
  CHECK_TRUE(IsRes(policy.Reconcile(SettingId::kResolution, row->descriptor,
      on_4k.resolution, measured_4k).effective, 3840, 2160));
  CHECK_TRUE(IsAutoResolution(ResolutionPreferenceForBoot(measured_1080, ResolutionV(3840, 2160))));
  CHECK_TRUE(IsRes(ResolutionPreferenceForBoot(measured_4k, ResolutionV(1920, 1080)), 1920, 1080));
  CHECK_TRUE(IsRes(ResolutionPreferenceForBoot(CapabilitySnapshot{}, ResolutionV(3840, 2160)), 3840, 2160));

  // A Retina M1 can present 2880x1800 but cannot allocate the 4.5 GiB
  // non-sparse resolve buffer needed by scale 3. Auto must retain 16:10.
  CapabilityInputs retina;
  retina.display_enumeration_available = true;
  retina.primary_display_size = {2880, 1800};
  retina.display_modes = {{2880, 1800}};
  retina.render_path = TitleRenderPath();
  retina.render_path.scales = {1, 2};
  const auto bounded = BuildCapabilitySnapshot(retina);
  const auto fitted = policy.Reconcile(SettingId::kResolution, row->descriptor,
      on_1080.resolution, bounded);
  CHECK_TRUE(IsRes(fitted.effective, 2304, 1440));
  CHECK_FALSE(fitted.corrected);  // Auto remains the saved preference.
  const auto plan = PlanGuestScreen(retina.render_path, {2304, 1440});
  CHECK_TRUE(plan.supported);
  CHECK_EQ(plan.guest_size.width, 1152);
  CHECK_EQ(plan.guest_size.height, 720);
  CHECK_EQ(plan.draw_scale, 2);
  retina.render_path.scales.push_back(3);
  CHECK_TRUE(IsRes(policy.Reconcile(SettingId::kResolution, row->descriptor,
      on_1080.resolution, BuildCapabilitySnapshot(retina)).effective, 2880, 1800));

  // Unknown hardware: the bounded conservative route, and it says so.
  const GraphicsRecommendation unknown = RecommendGraphics(CapabilitySnapshot{});
  CHECK_TRUE(unknown.applicable);
  CHECK_TRUE(unknown.conservative);
  CHECK_TRUE(IsAutoResolution(unknown.resolution));
  CHECK_TRUE(IsRes(policy.Reconcile(SettingId::kResolution, row->descriptor,
      unknown.resolution, CapabilitySnapshot{}).effective, 1280, 720));
  CHECK_TRUE(IsToken(unknown.anti_aliasing, "none"));
  CHECK_TRUE(IsToken(unknown.filtering, "native"));
  CHECK_TRUE(unknown.reason_key == "settings.graphics.automatic_display");

  // A backend with no verified label gets no AA, not a guessed one.
  CapabilityInputs unverified;
  unverified.display_enumeration_available = true;
  unverified.primary_display_size = {1920, 1080};
  unverified.render_path.base_sizes = {{1280, 720}, {1920, 1080}};
  unverified.renderers.push_back(GoodRenderer("d3d12", true, /*native_aa=*/""));
  CHECK_TRUE(IsToken(RecommendGraphics(BuildCapabilitySnapshot(unverified)).anti_aliasing, "none"));
}

void TestRecovery() {
  BeginCase("policy: the safe route uses the conservative graphics values");

  const CapabilitySnapshot caps = Machine(3840, 2160);

  // No failure recorded: the request comes back untouched (no boot-time re-optimizing).
  const GraphicsFallback intact = RecoverGraphics(caps, ResolutionV(3840, 2160), "d3d12", false);
  CHECK_FALSE(intact.needed);
  CHECK_TRUE(IsRes(intact.resolution, 3840, 2160));

  // A failure recorded: the floor - the title's own 720p, the active backend, no AA, native
  // filtering.
  const GraphicsFallback safe = RecoverGraphics(caps, ResolutionV(3840, 2160), "d3d12", true);
  CHECK_TRUE(safe.needed);
  CHECK_TRUE(IsRes(safe.resolution, 1280, 720));
  CHECK_TRUE(IsToken(safe.renderer, "d3d12"));
  CHECK_TRUE(IsToken(safe.anti_aliasing, "none"));
  CHECK_TRUE(IsToken(safe.filtering, "native"));
  CHECK_TRUE(safe.reason_key == "settings.graphics.recovered_from_failure");

  // Recovery also repairs a renderer that vanished while the failure was being recorded.
  const GraphicsFallback repaired =
      RecoverGraphics(Machine(1920, 1080), ResolutionV(1920, 1080), "vulkan", true);
  CHECK_TRUE(IsToken(repaired.renderer, "d3d12"));
}

// --- the service integration ----------------------------------------------------------------

void TestServiceIntegration() {
  BeginCase("policy: the service uses the reconciler - effective corrected, requested retained");

  std::error_code code;
  const fs::path base = fs::temp_directory_path(code) / "rb_blitz-settings-graphics";
  fs::remove_all(base, code);
  fs::create_directories(base, code);

  const fs::path settings_file = base / "settings.toml";
  {
    std::ofstream out(settings_file, std::ios::binary);
    out << "schema_version = 1\n\n[graphics]\nresolution = [3840, 2160]\n"
           "renderer = 'd3d12'\nanti_aliasing = 'native'\nfiltering = '16x'\n";
  }

  StorePaths paths;
  paths.settings_file = settings_file;
  paths.paths_file = base / "paths.toml";
  paths.legacy_profile = base / "launcher.toml";

  Service service(paths);
  service.Boot(nullptr, PathEntry{}, nullptr);
  CHECK_EQ(static_cast<uint64_t>(service.load_status()), static_cast<uint64_t>(DocumentStatus::kOk));

  // The machine this boot runs on: a 1080p monitor and a device that proved 4x filtering.
  CapabilityInputs inputs;
  inputs.display_enumeration_available = true;
  inputs.primary_display_size = {1920, 1080};
  inputs.display_modes = {{1920, 1080}};
  inputs.render_path.base_sizes = {{1280, 720}, {1920, 1080}};
  inputs.renderers.push_back(GoodRenderer("d3d12", true, "2x MSAA", /*ceiling=*/3));
  service.SetCapabilities(BuildCapabilitySnapshot(inputs));

  GraphicsReconciler reconciler;
  service.SetReconciler(&reconciler);

  // Requested keeps the user's 4K and 16x; effective is what this boot can actually apply.
  CHECK_TRUE(IsRes(service.RequestedValue(SettingId::kResolution), 3840, 2160));
  CHECK_TRUE(IsRes(service.EffectiveValue(SettingId::kResolution), 1920, 1080));
  CHECK_TRUE(IsToken(service.EffectiveValue(SettingId::kFiltering), "4x"));

  const Snapshot snapshot = service.GetSnapshot();
  const Descriptor* resolution = Find(snapshot.descriptors, SettingId::kResolution);
  CHECK_TRUE(resolution != nullptr);
  CHECK_EQ(resolution->choices.size(), 3u);  // Auto plus 1920x1080 and 1280x720

  // An unsupported size cannot be selected, and neither can a filtering step the device
  // never proved - both are refused at Set, not silently accepted and clamped later.
  const uint64_t txn = service.BeginEdit(service.revision());
  CHECK_TRUE(txn != 0);
  CHECK_FALSE(service
                  .Set(txn, SettingId::kResolution, ResolutionV(3840, 2160),
                       service.capability_revision())
                  .ok);
  CHECK_FALSE(service
                  .Set(txn, SettingId::kFiltering, EnumV("16x"), service.capability_revision())
                  .ok);
  CHECK_TRUE(service
                 .Set(txn, SettingId::kInterfaceResolution, EnumV("1280x720"),
                      service.capability_revision())
                 .ok);
  service.Cancel(txn);

  // A stale capability revision refuses the whole edit rather than clamping by index.
  const uint64_t stale_txn = service.BeginEdit(service.revision());
  CHECK_FALSE(service
                  .Set(stale_txn, SettingId::kResolution, ResolutionV(1920, 1080),
                       service.capability_revision() + 1)
                  .ok);
  service.Cancel(stale_txn);

  fs::remove_all(base, code);
}

}  // namespace

void TestGraphicsBootJournal() {
  BeginCase("graphics startup recovers a failed boot, retries the request once, and never loops");
  const auto directory = std::filesystem::temp_directory_path() / "rb-blitz-graphics-boot-test";
  std::filesystem::create_directories(directory);
  const auto file = directory / "settings.toml";
  std::error_code ec;
  std::filesystem::remove(directory / "settings.toml.graphics-boot.toml", ec);
  const GraphicsValues safe = {{SettingId::kRenderer, EnumV("d3d12")},
      {SettingId::kResolution, ResolutionV(1280, 720)},
      {SettingId::kAntiAliasing, EnumV("none")}, {SettingId::kFiltering, EnumV("native")}};
  auto wanted = safe;
  wanted[SettingId::kResolution] = ResolutionV(1920, 1080);
  std::string error;
  {
    GraphicsBootState first;
    CHECK_TRUE(first.Open(file, &error));
    CHECK_TRUE(IsRes(first.Select(safe, safe, safe, false).at(SettingId::kResolution), 1280, 720));
    CHECK_FALSE(first.recovered());
    CHECK_FALSE(first.retrying());
    CHECK_TRUE(first.Begin(safe, &error));
    GraphicsBootState concurrent;
    CHECK_FALSE(concurrent.Open(file, &error));  // a live boot is never treated as a crash
    CHECK_TRUE(first.Presented(&error));
  }
  {
    // A boot interrupted before its first frame carries no failure evidence.
    GraphicsBootState interrupted;
    CHECK_TRUE(interrupted.Open(file, &error));
    CHECK_TRUE(IsRes(interrupted.Select(wanted, wanted, safe, false).at(SettingId::kResolution), 1920,
                     1080));
    CHECK_TRUE(interrupted.Begin(wanted, &error));
  }
  {
    GraphicsBootState failed;
    CHECK_TRUE(failed.Open(file, &error));
    CHECK_TRUE(IsRes(failed.Select(wanted, wanted, safe, false).at(SettingId::kResolution), 1920,
                     1080));
    CHECK_FALSE(failed.recovered());
    CHECK_TRUE(failed.Begin(wanted, &error));
    CHECK_TRUE(failed.Rejected(&error));
    CHECK_TRUE(failed.Closed(&error));
  }
  {
    GraphicsBootState recovery;
    CHECK_TRUE(recovery.Open(file, &error));
    const auto effective = recovery.Select(wanted, wanted, safe, false);
    CHECK_TRUE(recovery.recovered());
    CHECK_FALSE(recovery.retrying());
    CHECK_TRUE(IsRes(effective.at(SettingId::kResolution), 1280, 720));
    CHECK_TRUE(recovery.Begin(effective, &error));
    CHECK_TRUE(recovery.Presented(&error));
  }
  {
    // ... and it is retried exactly once on a later boot; when the retry presents, it proved the
    // request and the recovery is over.
    GraphicsBootState retry;
    CHECK_TRUE(retry.Open(file, &error));
    CHECK_TRUE(IsRes(retry.Select(wanted, wanted, safe, false).at(SettingId::kResolution), 1920,
                     1080));
    CHECK_TRUE(retry.retrying());
    CHECK_FALSE(retry.recovered());
    CHECK_TRUE(retry.Begin(wanted, &error));
    CHECK_TRUE(retry.Presented(&error));
  }
  {
    GraphicsBootState healed;
    CHECK_TRUE(healed.Open(file, &error));
    CHECK_TRUE(IsRes(healed.Select(wanted, wanted, safe, false).at(SettingId::kResolution), 1920,
                     1080));
    CHECK_FALSE(healed.recovered());
    CHECK_FALSE(healed.retrying());
  }
  // A request that fails a second time keeps the recovery values until it changes: no retry loop.
  auto bigger = wanted;
  bigger[SettingId::kResolution] = ResolutionV(2560, 1440);
  {
    GraphicsBootState failed;
    CHECK_TRUE(failed.Open(file, &error));
    CHECK_TRUE(IsRes(failed.Select(bigger, bigger, safe, false).at(SettingId::kResolution), 2560,
                     1440));
    CHECK_TRUE(failed.Begin(bigger, &error));
    CHECK_TRUE(failed.Rejected(&error));
  }
  {
    GraphicsBootState recovery;
    CHECK_TRUE(recovery.Open(file, &error));
    const auto effective = recovery.Select(bigger, bigger, safe, false);
    CHECK_TRUE(recovery.recovered());
    CHECK_TRUE(recovery.Begin(effective, &error));
    CHECK_TRUE(recovery.Presented(&error));
  }
  {
    GraphicsBootState retry;
    CHECK_TRUE(retry.Open(file, &error));
    CHECK_TRUE(IsRes(retry.Select(bigger, bigger, safe, false).at(SettingId::kResolution), 2560,
                     1440));
    CHECK_TRUE(retry.retrying());
    CHECK_TRUE(retry.Begin(bigger, &error));
    CHECK_TRUE(retry.Rejected(&error));
  }
  {
    GraphicsBootState latched;
    CHECK_TRUE(latched.Open(file, &error));
    const auto effective = latched.Select(bigger, bigger, safe, false);
    CHECK_TRUE(latched.recovered());
    CHECK_FALSE(latched.retrying());
    // The recovery value is the last boot that presented (episode 1 healed at 1920x1080), not a
    // fixed floor - the title is on whatever was last known good.
    CHECK_TRUE(IsRes(effective.at(SettingId::kResolution), 1920, 1080));
    CHECK_TRUE(latched.Begin(effective, &error));
    CHECK_TRUE(latched.Presented(&error));
  }
  {
    GraphicsBootState still_latched;
    CHECK_TRUE(still_latched.Open(file, &error));
    CHECK_TRUE(IsRes(
        still_latched.Select(bigger, bigger, safe, false).at(SettingId::kResolution), 1920, 1080));
    CHECK_TRUE(still_latched.recovered());
    CHECK_FALSE(still_latched.retrying());
  }
  {
    // A changed choice is a fresh attempt even when it resolves to the same pixels: `Auto` and
    // the explicit size it resolves to are different requests (the owner's installed-copy case).
    GraphicsBootState chosen_instead;
    CHECK_TRUE(chosen_instead.Open(file, &error));
    auto auto_wanted = bigger;
    auto_wanted[SettingId::kResolution] = ResolutionV(0, 0);
    const auto effective = chosen_instead.Select(auto_wanted, bigger, safe, false);
    CHECK_FALSE(chosen_instead.recovered());
    CHECK_FALSE(chosen_instead.retrying());
    CHECK_TRUE(IsRes(effective.at(SettingId::kResolution), 2560, 1440));
    CHECK_TRUE(chosen_instead.Begin(bigger, &error));
    CHECK_TRUE(chosen_instead.Presented(&error));
  }
  // A clean close during the retry boot is not a verdict: the retry is not spent.
  auto small = wanted;
  small[SettingId::kResolution] = ResolutionV(1600, 900);
  {
    GraphicsBootState failed;
    CHECK_TRUE(failed.Open(file, &error));
    CHECK_TRUE(IsRes(failed.Select(small, small, safe, false).at(SettingId::kResolution), 1600,
                     900));
    CHECK_TRUE(failed.Begin(small, &error));
    CHECK_TRUE(failed.Rejected(&error));
  }
  {
    GraphicsBootState recovery;
    CHECK_TRUE(recovery.Open(file, &error));
    const auto effective = recovery.Select(small, small, safe, false);
    CHECK_TRUE(recovery.recovered());
    CHECK_TRUE(recovery.Begin(effective, &error));
    CHECK_TRUE(recovery.Presented(&error));
  }
  {
    GraphicsBootState interrupted_retry;
    CHECK_TRUE(interrupted_retry.Open(file, &error));
    CHECK_TRUE(IsRes(interrupted_retry.Select(small, small, safe, false).at(SettingId::kResolution),
                     1600, 900));
    CHECK_TRUE(interrupted_retry.retrying());
    CHECK_TRUE(interrupted_retry.Begin(small, &error));
  }
  {
    GraphicsBootState close_during_retry;
    CHECK_TRUE(close_during_retry.Open(file, &error));
    CHECK_TRUE(IsRes(close_during_retry.Select(small, small, safe, false).at(SettingId::kResolution),
                     1600, 900));
    CHECK_TRUE(close_during_retry.retrying());
    CHECK_FALSE(close_during_retry.recovered());
    CHECK_TRUE(close_during_retry.Begin(small, &error));
    CHECK_TRUE(close_during_retry.Closed(&error));  // quit during loading: no verdict
  }
  {
    GraphicsBootState retried_again;
    CHECK_TRUE(retried_again.Open(file, &error));
    CHECK_TRUE(IsRes(retried_again.Select(small, small, safe, false).at(SettingId::kResolution),
                     1600, 900));
    CHECK_TRUE(retried_again.retrying());
    CHECK_FALSE(retried_again.recovered());
    CHECK_TRUE(retried_again.Begin(small, &error));
    CHECK_TRUE(retried_again.Presented(&error));
  }
  {
    GraphicsBootState clean;
    CHECK_TRUE(clean.Open(file, &error));
    CHECK_TRUE(IsRes(clean.Select(small, small, safe, false).at(SettingId::kResolution), 1600,
                     900));
    CHECK_FALSE(clean.recovered());
    CHECK_FALSE(clean.retrying());
  }
  CHECK_FALSE(std::filesystem::exists(file)); // requested preferences were never rewritten
  std::filesystem::remove_all(directory, ec);
}

void TestAspectAndRenderScale() {
  BeginCase("aspect and scale keep the same guest layout and presentation proportions");
  const auto limits = TitleRenderPath();
  for (int scale : {1,2,3}) {
    const auto mac = PlanRenderSettings(limits, {2880,1800}, "auto", scale);
    CHECK_TRUE(mac.supported);
    CHECK_TRUE(IsSize(mac.guest_size, 1152,720));
    CHECK_EQ(mac.draw_scale, scale);
    CHECK_TRUE(IsSize(PlanRenderSettings(limits, {1280,720}, "16:9", scale).guest_size,1280,720));
    CHECK_TRUE(IsSize(PlanRenderSettings(limits, {1280,720}, "4:3", scale).guest_size,960,720));
    CHECK_TRUE(IsSize(PlanRenderSettings(limits, {1280,720}, "21:9", scale).guest_size,1680,720));
    CHECK_TRUE(IsSize(PlanRenderSettings(limits, {1280,720}, "32:9", scale).guest_size,1920,540));
  }
  BeginCase("portrait plans crop horizontally at every render scale without widening landscape offers");
  for (int scale : {1, 2, 3}) {
    const auto portrait = PlanRenderSettings(limits, {1920, 1080}, "16:9", scale, "portrait");
    CHECK_TRUE(portrait.supported);
    CHECK_TRUE(IsSize(portrait.guest_size, 1280, 720));
    CHECK_EQ(portrait.draw_scale, scale);
    CHECK_TRUE(PlanGuestScreen(limits, {1280 * scale, 720 * scale}).supported);
    CHECK_FALSE(PlanGuestScreen(limits, {400 * scale, 720 * scale}).supported);
    const auto native = PlanRenderSettings(limits, {1800, 2880}, "auto", scale, "portrait");
    CHECK_TRUE(IsSize(native.guest_size, 1152, 720));
    const auto desktop = PlanRenderSettings(limits, {2880, 1800}, "auto", scale, "portrait");
    CHECK_TRUE(IsSize(desktop.guest_size, 1152, 720));
  }
  CHECK_FALSE(PlanRenderSettings(limits, {1280,720}, "16:9", 1, "invalid").supported);
  CHECK_FALSE(PlanRenderSettings(limits, {1280,720}, "99:1", 1).supported);
  CHECK_FALSE(PlanRenderSettings(limits, {1280,720}, "auto", 4).supported);
  CapabilityInputs inputs;
  inputs.render_path = limits;
  inputs.primary_display_size = {3840,2160};
  inputs.system_memory_mb = 8192;
  CHECK_EQ(BuildCapabilitySnapshot(inputs).recommended_render_scale,1);
  inputs.system_memory_mb = 16384;
  CHECK_EQ(BuildCapabilitySnapshot(inputs).recommended_render_scale,2);
  inputs.system_memory_mb = 32768;
  CHECK_EQ(BuildCapabilitySnapshot(inputs).recommended_render_scale,3);
  inputs.primary_display_size = {3840,1080};
  CHECK_EQ(BuildCapabilitySnapshot(inputs).recommended_render_scale,2);
  inputs.primary_display_size = {1280,720};
  CHECK_EQ(BuildCapabilitySnapshot(inputs).recommended_render_scale,1);
}

void TestProfileResolveTextures() {
  BeginCase("profile textures: lock outputs accept high-bit guest addresses and clear both resources");
  const std::array<uint32_t, 2> resources{0xA0001000u, 0xA0002000u};
  std::vector<uint32_t> locked, cleared, unlocked;
  std::vector<size_t> clear_sizes;
  CHECK_TRUE(InitializeProfileResolveTextures(resources, 640, 360,
      [&](uint32_t resource) {
        locked.push_back(resource);
        return ProfileTextureLock{2560, resource + 0x10000};
      },
      [&](uint32_t data, size_t bytes) { cleared.push_back(data); clear_sizes.push_back(bytes); },
      [&](uint32_t resource) { unlocked.push_back(resource); }));
  CHECK_TRUE(locked == std::vector<uint32_t>(resources.begin(), resources.end()));
  CHECK_TRUE(unlocked == locked);
  CHECK_TRUE(cleared == std::vector<uint32_t>({0xA0011000u, 0xA0012000u}));
  CHECK_TRUE(clear_sizes == std::vector<size_t>({983040, 983040}));

  BeginCase("profile textures: absent lock data refuses the replacement without clearing address zero");
  for (const uint32_t absent : resources) {
    locked.clear(); cleared.clear(); unlocked.clear();
    CHECK_FALSE(InitializeProfileResolveTextures(resources, 1280, 720,
        [&](uint32_t resource) {
          locked.push_back(resource);
          return ProfileTextureLock{5120, resource == absent ? 0u : resource + 0x10000};
        },
        [&](uint32_t data, size_t) { cleared.push_back(data); },
        [&](uint32_t resource) { unlocked.push_back(resource); }));
    const size_t completed = absent == resources.front() ? 0 : 1;
    CHECK_EQ(locked.size(), completed + 1);
    CHECK_EQ(cleared.size(), completed);
    CHECK_EQ(unlocked.size(), completed);
    CHECK_TRUE(std::none_of(cleared.begin(), cleared.end(), [](uint32_t data) { return data == 0; }));
  }
}

void TestProfileTextureUsers() {
  BeginCase("profile replacement rebinds scene wrappers and all native sampler slots before release");
  const std::array<uint32_t, 5> old{0xA0001000, 0xA0002000, 0xA0003000, 0xA0004000, 0xA0005000};
  const std::array<uint32_t, 5> fresh{0xA1001000, 0xA1002000, 0xA1003000, 0xA1004000, 0xA1005000};
  const std::array<uint32_t, 3> wrappers{100, 200, 300};
  std::map<uint32_t, uint32_t> wrapped{{100,old[0]}, {200,old[1]}, {300,old[4]}};
  std::array<uint32_t, 26> samplers{};
  samplers[0] = old[0]; samplers[1] = old[1]; samplers[2] = old[2];
  samplers[3] = old[3]; samplers[16] = old[4]; samplers[25] = old[0];
  samplers[7] = 0xB0001000;
  int rebound = 0, visited = 0;
  RebindProfileTextureUsers(old, fresh, wrappers,
      [&](uint32_t stage) { ++visited; return samplers[stage]; },
      [&](uint32_t stage, uint32_t texture) { samplers[stage] = texture; ++rebound; },
      [&](uint32_t wrapper, uint32_t texture) { wrapped[wrapper] = texture; });
  CHECK_EQ(visited, 26); CHECK_EQ(rebound, 6);
  CHECK_EQ(samplers[0], fresh[0]); CHECK_EQ(samplers[1], fresh[1]);
  CHECK_EQ(samplers[2], fresh[2]); CHECK_EQ(samplers[3], fresh[3]);
  CHECK_EQ(samplers[16], fresh[4]); CHECK_EQ(samplers[25], fresh[0]);
  CHECK_EQ(samplers[7], 0xB0001000u); CHECK_EQ(samplers[8], 0u);
  CHECK_EQ(wrapped.at(100), fresh[0]); CHECK_EQ(wrapped.at(200), fresh[1]);
  CHECK_EQ(wrapped.at(300), fresh[4]);
  for (auto retired : old) {
    CHECK_TRUE(std::find(samplers.begin(), samplers.end(), retired) == samplers.end());
    for (const auto& [wrapper, texture] : wrapped) CHECK_TRUE(texture != retired);
  }
  BeginCase("profile replacement tolerates absent wrappers and preserves unrelated bindings");
  RebindProfileTextureUsers(old, fresh, {0,0,0},
      [&](uint32_t stage) { return samplers[stage]; },
      [&](uint32_t, uint32_t) { CHECK_TRUE(false); },
      [&](uint32_t, uint32_t) { CHECK_TRUE(false); });
}

void TestSafeResolutionProfiles() {
  BeginCase("graphics recovery: both contexts use safe profiles without replacing unrelated choices");
  for (const auto& [native, expected] : std::initializer_list<std::pair<DisplayMode, const char*>>{
       {{2560, 1080}, "1707x720"}, {{1280, 720}, "native"}, {{1024, 600}, "native"}}) {
    std::map<SettingId, Value> safe{{SettingId::kFiltering, EnumV("4x")},
                                   {SettingId::kInterfaceResolution, EnumV("native")},
                                   {SettingId::kGameplayResolution, EnumV("native")}};
    AddSafeResolutionProfiles(safe, native);
    CHECK_TRUE(IsToken(safe.at(SettingId::kInterfaceResolution), expected));
    CHECK_TRUE(IsToken(safe.at(SettingId::kGameplayResolution), expected));
    CHECK_EQ(safe.at(SettingId::kInterfaceRenderScale).integer, 720);
    CHECK_EQ(safe.at(SettingId::kGameplayRenderScale).integer, 720);
    CHECK_TRUE(IsToken(safe.at(SettingId::kFiltering), "4x"));
  }
}

void TestProfileResolutionChoices() {
  BeginCase("desktop profiles keep one aspect across all quality tiers");
  for (const auto& [native, expected] :
       std::initializer_list<std::pair<DisplayMode, const char*>>{
         {{2560, 1080}, "native,2133x900,1707x720"},
         {{3440, 1440}, "native,2580x1080,2150x900,1720x720"},
         {{1920, 1200}, "native,1728x1080,1440x900,1152x720"},
         {{1600, 1200}, "native,1440x1080,1200x900,960x720"},
         {{1920, 1080}, "native,1600x900,1280x720"},
         {{1280, 720}, "native"}, {{1024, 600}, "native"}}) {
    const auto choices = ProfileResolutionChoices(native);
    CHECK_TRUE(choices.front().token == "native");
    CHECK_TRUE(choices.front().label == ResolutionToken(native));
    std::string tokens;
    DisplayMode previous = native;
    for (size_t i = 0; i < choices.size(); ++i) {
      if (!tokens.empty()) tokens += ',';
      tokens += choices[i].token;
      if (i == 0) continue;
      const auto size = ProfileResolution(choices[i].token, native);
      CHECK_TRUE(size.width > 0 && size.width <= native.width);
      CHECK_TRUE(size.height >= 720 && size.height <= native.height);
      CHECK_TRUE(size.height < previous.height ||
                 (size.height == previous.height && size.width < previous.width));
      CHECK_FALSE(IsSize(size, native.width, native.height));
      CHECK_TRUE(choices[i].label == ResolutionToken(size));
      CHECK_TRUE(std::abs(int64_t(size.width) * native.height -
                          int64_t(size.height) * native.width) <= native.height / 2);
      previous = size;
    }
    CHECK_TRUE(tokens == expected);
  }
  for (const auto invalid : {DisplayMode{0, 1080}, {-1, 720}, {1920, 0}, {1920, -1}}) {
    const auto choices = ProfileResolutionChoices(invalid);
    CHECK_EQ(choices.size(), 1);
    CHECK_TRUE(choices.front().token == "native");
    CHECK_TRUE(choices.front().label == "1280x720");
  }
}

void TestProfileAspectService() {
  BeginCase("graphics reconciler retains saved quality while the aspect policy converts width");
  Service service({});
  service.Boot(nullptr, PathEntry{}, nullptr);
  CapabilitySnapshot caps;
  caps.primary_display_size = {2560,1080};
  GraphicsReconciler reconciler;
  service.SetReconciler(&reconciler);
  service.SetCapabilities(caps);
  service.store().document().values[SettingId::kInterfaceResolution] = EnumV("1280x720");
  service.store().document().values[SettingId::kGameplayResolution] = EnumV("1600x900");
  CHECK_TRUE(IsToken(service.EffectiveValue(SettingId::kInterfaceResolution), "1707x720"));
  CHECK_TRUE(IsToken(service.EffectiveValue(SettingId::kGameplayResolution), "2133x900"));
  CHECK_TRUE(IsToken(service.RequestedValue(SettingId::kInterfaceResolution), "1280x720"));
  CHECK_TRUE(IsToken(service.RequestedValue(SettingId::kGameplayResolution), "1600x900"));
  BeginCase("graphics recovery adopts the working aspect before planning profile dimensions");
  Value force; force.kind = ValueKind::kBool; force.boolean = true;
  service.SetBootValues({{SettingId::kForce16By9, force}}, "settings.graphics.recovered_from_failure");
  CHECK_TRUE(IsSize(service.ResolutionProfileDisplay(), 1920,1080));
  CHECK_TRUE(service.DescriptorFor(SettingId::kInterfaceResolution)->choices.front().label == "1920x1080");
  CHECK_TRUE(IsToken(service.EffectiveValue(SettingId::kInterfaceResolution), "1280x720"));
  CHECK_TRUE(IsToken(service.EffectiveValue(SettingId::kGameplayResolution), "1600x900"));
}

void TestResolutionProfileCrashRecovery() {
  BeginCase("render profile recovery requires an explicit allocation rejection");
  std::error_code code;
  const auto base = fs::temp_directory_path(code) / "rb_blitz-profile-recovery";
  fs::remove_all(base, code);
  fs::create_directories(base, code);
  const auto file = base / "settings.toml";
  const auto interface = SettingId::kInterfaceRenderScale;
  const auto gameplay = SettingId::kGameplayRenderScale;
  Value native;
  native.kind = ValueKind::kInt;
  native.integer = 10;
  const GraphicsValues requested{{interface, native}, {gameplay, native}};
  std::string error;
  {
    ResolutionProfileState journal;
    CHECK_TRUE(journal.Open(file, &error));
    CHECK_FALSE(journal.Recover(requested, &error));
    CHECK_FALSE(journal.Rejected(&error));
    CHECK_TRUE(journal.Begin(requested, interface, "native-menu", &error));
    CHECK_TRUE(journal.Begin(requested, gameplay, "native-game", &error));
    // A guest crash or abrupt app termination leaves these attempts on disk.
  }
  {
    ResolutionProfileState journal;
    CHECK_TRUE(journal.Open(file, &error));
    CHECK_FALSE(journal.Recover(requested, &error));
    CHECK_TRUE(journal.Begin(requested, interface, "native-menu", &error));
    CHECK_TRUE(journal.Closed(&error));
  }

  BeginCase("legacy latches cannot identify what caused the previous exit");
  {
    // This request would have matched both the old failed field and pending state.
    const auto path = base / "settings.toml.render-profiles.toml";
    std::ofstream legacy(path);
    legacy << "schema_version = 1\n"
              "request = \"interface_render_scale=10;gameplay_render_scale=10;\"\n"
              "failed = \"interface_render_scale=10;gameplay_render_scale=10;\"\n"
              "[pending]\ninterface_render_scale = \"native-menu\"\n";
    legacy.close();
    ResolutionProfileState journal;
    CHECK_TRUE(journal.Open(file, &error));
    CHECK_FALSE(journal.Recover(requested, &error));
  }

  BeginCase("an explicit rejection survives shutdown until the saved request changes");
  for (const bool clean_close : {false, true}) {
    const auto refused = base / (clean_close ? "refused-close.toml" : "refused-crash.toml");
    {
      ResolutionProfileState journal;
      CHECK_TRUE(journal.Open(refused, &error));
      CHECK_FALSE(journal.Recover(requested, &error));
      // A live mobile attempt can stay in memory until a backend refusal.
      CHECK_TRUE(journal.Begin(requested, gameplay, "native-game", &error, false));
      CHECK_TRUE(journal.Rejected(&error));
      if (clean_close) CHECK_TRUE(journal.Closed(&error));
    }
    {
      ResolutionProfileState journal;
      CHECK_TRUE(journal.Open(refused, &error));
      CHECK_TRUE(journal.Recover(requested, &error));
      auto safe = requested;
      safe[interface].integer = safe[gameplay].integer = 720;
      CHECK_TRUE(journal.Begin(safe, interface, "safe-menu", &error));
      CHECK_TRUE(journal.Closed(&error));
    }
    {
      ResolutionProfileState journal;
      CHECK_TRUE(journal.Open(refused, &error));
      CHECK_TRUE(journal.Recover(requested, &error));
      auto changed = requested;
      changed[gameplay].integer = 720;
      CHECK_FALSE(journal.Recover(changed, &error));
      CHECK_TRUE(journal.Begin(changed, gameplay, "720-game", &error));
      CHECK_TRUE(journal.Closed(&error));
    }
  }
  BeginCase("automatic render refusal is isolated from the same Manual tiers");
  const auto automatic_file = base / "automatic.toml";
  auto automatic = requested;
  automatic[SettingId::kMobileRenderScaleMode] = EnumV("quality");
  {
    ResolutionProfileState journal;
    CHECK_TRUE(journal.Open(automatic_file, &error));
    CHECK_FALSE(journal.Recover(automatic, &error));
    CHECK_TRUE(journal.Begin(automatic, gameplay, "3403x1565/240x522@3", &error));
    CHECK_TRUE(journal.Rejected(&error));
  }
  {
    ResolutionProfileState journal;
    CHECK_TRUE(journal.Open(automatic_file, &error));
    CHECK_TRUE(journal.Recover(automatic, &error));
    CHECK_FALSE(journal.Recover(requested, &error));
  }
  CHECK_FALSE(fs::exists(file));
  fs::remove_all(base, code);
}

void TestXboxPerformancePlusRecovery() {
  BeginCase("Xbox recovery keeps adaptive capacity and saves either live mode");
  std::error_code code;
  const auto base = fs::temp_directory_path(code) / "rb_blitz-xbox-performance-plus-recovery";
  fs::remove_all(base, code);
  fs::create_directories(base, code);
  constexpr auto mode_id = SettingId::kMobileRenderScaleMode;
  constexpr auto interface = SettingId::kInterfaceRenderScale;
  constexpr auto gameplay = SettingId::kGameplayRenderScale;
  const auto xbox = schema::SettingsForRelease(schema::HostPlatform::kXbox, "0.1.0");
  const Value tier{.kind = ValueKind::kInt, .integer = 1440};
  const GraphicsValues adaptive{{interface, tier}, {gameplay, tier}, {mode_id, EnumV("quality")}};

  for (const auto* mode : {"quality", "performance"}) {
    const auto file = base / (std::string(mode) + ".toml");
    const auto set_mode = [&](Service& service, const char* token) {
      const auto snapshot = service.GetSnapshot();
      const auto transaction = service.BeginEdit(snapshot.revision);
      CHECK_TRUE(service.Set(transaction, mode_id, EnumV(token), snapshot.capabilities.revision).ok);
      CHECK_TRUE(service.Commit(transaction).status == CommitStatus::kSaved);
    };
    std::string error;
    {
      Service service({.settings_file = file}, xbox);
      CHECK_TRUE(service.Boot(nullptr, {}, nullptr) == DocumentStatus::kMissing);
      set_mode(service, "quality");
      GraphicsBootState startup;
      ResolutionProfileState profiles;
      CHECK_TRUE(startup.Open(file, &error));
      CHECK_TRUE(profiles.Open(file, &error));
      startup.Select(adaptive, adaptive, adaptive, false);
      CHECK_TRUE(startup.Begin(adaptive, &error));
      CHECK_TRUE(startup.Rejected(&error));
      CHECK_FALSE(profiles.Recover(adaptive, &error));
      CHECK_TRUE(profiles.Begin(adaptive, gameplay, "1440p@3", &error));
      CHECK_TRUE(profiles.Rejected(&error));
    }
    {
      Service service({.settings_file = file}, xbox);
      CHECK_TRUE(service.Boot(nullptr, {}, nullptr) == DocumentStatus::kOk);
      GraphicsBootState startup;
      ResolutionProfileState profiles;
      CHECK_TRUE(startup.Open(file, &error));
      CHECK_TRUE(profiles.Open(file, &error));
      CHECK_TRUE(profiles.Recover(adaptive, &error));
      auto requested = adaptive;
      auto effective = startup.Select(adaptive, adaptive, adaptive, true);
      CHECK_TRUE(startup.recovered());
      SelectXboxPerformancePlusRecovery(service, startup, profiles, requested, effective, &error);
      CHECK_TRUE(error.empty());
      CHECK_TRUE(IsToken(service.RequestedValue(mode_id), "performance_plus"));
      CHECK_TRUE(IsToken(service.EffectiveValue(mode_id), "performance_plus"));
      CHECK_TRUE(IsToken(requested.at(mode_id), "performance_plus"));
      CHECK_TRUE(effective.at(interface).integer == 720);
      CHECK_TRUE(effective.at(gameplay).integer == 720);
      const auto policy = XboxAdaptiveRenderPolicy(XboxModel::kSeriesX, {3840, 2160}, 5120);
      const auto pixels = service.RenderScalePixels(interface, effective.at(interface).integer);
      const auto recovered = XboxRecoveryModeCeiling(
          XboxMobileModeCeiling(policy), SelectedResolutionProfileDrawScale(pixels, pixels), true);
      CHECK_EQ(recovered.interface_tier, 2160);
      CHECK_EQ(recovered.gameplay_tier, 2160);
      CHECK_EQ(recovered.capacity, 3);
      const auto frame = ProfileGuestFrame(pixels, recovered.capacity);
      CHECK_TRUE(frame.supported);
      CHECK_EQ(frame.guest_size.height * frame.draw_scale, 720);
      CHECK_TRUE(startup.Begin(effective, &error));
      CHECK_TRUE(startup.Presented(&error));
      CHECK_TRUE(profiles.Begin(requested, interface, "720p@3", &error));
      CHECK_TRUE(service.DescriptorFor(mode_id)->strategy == ApplicationStrategy::kHot);
      set_mode(service, mode);
      CHECK_TRUE(IsToken(service.EffectiveValue(mode_id), mode));
      CHECK_TRUE(profiles.Closed(&error));
    }
    {
      Service service({.settings_file = file}, xbox);
      CHECK_TRUE(service.Boot(nullptr, {}, nullptr) == DocumentStatus::kOk);
      auto requested = adaptive;
      requested[mode_id] = service.EffectiveValue(mode_id);
      CHECK_TRUE(IsToken(requested.at(mode_id), mode));
      GraphicsBootState startup;
      ResolutionProfileState profiles;
      CHECK_TRUE(startup.Open(file, &error));
      CHECK_TRUE(profiles.Open(file, &error));
      CHECK_FALSE(profiles.Recover(requested, &error));
      const auto effective = startup.Select(requested, requested, requested, false);
      CHECK_FALSE(startup.recovered());
      CHECK_FALSE(startup.retrying());
      CHECK_TRUE(effective.at(interface).integer == 1440);
      CHECK_TRUE(effective.at(gameplay).integer == 1440);
    }
  }
  fs::remove_all(base, code);
}

void TestMobileOrientationRecovery() {
  BeginCase("graphics recovery reconciles legacy orientation keys out of mobile journal signatures");
  std::error_code code;
  const auto base = fs::temp_directory_path(code) / "rb_blitz-window-orientation-recovery";
  fs::remove_all(base, code);
  fs::create_directories(base, code);
  const auto file = base / "settings.toml";
  std::string error;
  const auto interface = SettingId::kInterfaceOrientation;
  const auto gameplay = SettingId::kGameplayOrientation;
  const auto filtering = SettingId::kFiltering;
  GraphicsValues current{{interface, EnumV("portrait")}, {gameplay, EnumV("landscape")},
                         {filtering, EnumV("16x")}};
  const GraphicsValues safe{{interface, EnumV("portrait")}, {filtering, EnumV("auto")}};
  {
    GraphicsBootState legacy;
    CHECK_TRUE(legacy.Open(file, &error));
    auto previous = current;
    previous[interface] = EnumV("landscape");
    previous[gameplay] = EnumV("portrait");
    previous[filtering] = EnumV("4x");
    CHECK_TRUE(legacy.Begin(previous, &error));
    CHECK_TRUE(legacy.Presented(&error));
    auto refused = previous;
    refused[filtering] = EnumV("16x");
    legacy.Select(refused, refused, safe, false);
    CHECK_TRUE(legacy.Begin(refused, &error));
    CHECK_TRUE(legacy.Rejected(&error));

    ResolutionProfileState old_scale;
    CHECK_TRUE(old_scale.Open(file, &error));
    CHECK_TRUE(old_scale.Begin(refused, SettingId::kGameplayRenderScale, "test", &error));
    CHECK_TRUE(old_scale.Rejected(&error));
  }
  {
    GraphicsBootState mobile;
    CHECK_TRUE(mobile.Open(file, &error, true));
    const auto recovered = mobile.Select(current, current, safe, false);
    CHECK_TRUE(mobile.recovered());
    CHECK_TRUE(IsToken(recovered.at(filtering), "4x"));
    CHECK_FALSE(recovered.contains(interface));
    CHECK_FALSE(recovered.contains(gameplay));
    const auto forced = mobile.Select(current, current, safe, true);
    CHECK_TRUE(IsToken(forced.at(filtering), "auto"));
    CHECK_FALSE(forced.contains(interface));

    ResolutionProfileState mobile_scale;
    CHECK_TRUE(mobile_scale.Open(file, &error, true));
    CHECK_TRUE(mobile_scale.Recover(current, &error));
    current[filtering] = EnumV("8x");
    CHECK_FALSE(mobile_scale.Recover(current, &error));
  }
  fs::remove_all(base, code);
}

void TestSafeProfileDefaultsAndRestore() {
  BeginCase("first boot and Restore Recommended use Auto desktop ceilings and conservative mobile tiers");
  std::error_code code;
  const auto base = fs::temp_directory_path(code) / "rb_blitz-profile-defaults";
  fs::remove_all(base, code);
  fs::create_directories(base, code);
  for (const auto platform : {schema::HostPlatform::kIOS, schema::HostPlatform::kAndroid,
                             schema::HostPlatform::kWindows}) {
    const auto file = base / (std::to_string(int(platform)) + ".toml");
    StorePaths paths; paths.settings_file = file;
    const auto release = schema::SettingsForRelease(platform, "test");
    CapabilitySnapshot caps; caps.primary_display_size = {2622,1206};
    {
      Service service(paths, release);
      service.Boot(nullptr, {}, nullptr);
      service.SetCapabilities(caps);
      if (schema::IsMobile(platform)) {
        for (const auto id : {SettingId::kInterfaceRenderScale, SettingId::kGameplayRenderScale}) {
          CHECK_EQ(service.EffectiveValue(id).integer, 720);
          Value native; native.kind = ValueKind::kInt; native.integer = 10;
          service.store().MarkChanged(id, native, Origin::kManual);
        }
      } else {
        for (const auto id : {SettingId::kInterfaceResolution, SettingId::kGameplayResolution}) {
          CHECK_TRUE(service.EffectiveValue(id).text == "native");
          service.store().MarkChanged(id, EnumV("1565x720"), Origin::kManual);
        }
      }
      CHECK_TRUE(service.store().Save().errors.empty());
      const auto txn = service.BeginEdit(service.revision());
      CHECK_TRUE(service.StageRestore(txn, Service::RestoreProfile::kRecommended).ok);
      CHECK_TRUE(service.Commit(txn).status == CommitStatus::kSaved);
      if (schema::IsMobile(platform)) {
        CHECK_EQ(service.EffectiveValue(SettingId::kInterfaceRenderScale).integer, 720);
        CHECK_EQ(service.EffectiveValue(SettingId::kGameplayRenderScale).integer, 720);
      } else {
        CHECK_TRUE(service.EffectiveValue(SettingId::kInterfaceResolution).text == "native");
      }
    }
    Service restarted(paths, release);
    restarted.Boot(nullptr, {}, nullptr);
    restarted.SetCapabilities(caps);
    if (schema::IsMobile(platform))
      CHECK_EQ(restarted.EffectiveValue(SettingId::kInterfaceRenderScale).integer, 720);
    else CHECK_TRUE(restarted.EffectiveValue(SettingId::kInterfaceResolution).text == "native");
  }
  fs::remove_all(base, code);
}

int main() {
  BeginCase("graphics recovery explains the fallback once after short-boot discovery reaches the menu");
  rb_blitz::loading::CrashDialogState recovery;
  recovery.graphics_recovered = true;
  recovery.fast_startup = true;
  bool answer = false;
  recovery.Query("rbbz-load/recovery/active", &answer); CHECK_TRUE(answer);
  recovery.Query("rbbz-load/recovery/start", &answer); CHECK_FALSE(answer);
  recovery.Query("rbbz-load/recovery/popup", &answer); CHECK_FALSE(answer);
  recovery.menu_ready = true;
  recovery.Query("rbbz-load/recovery/start", &answer); CHECK_TRUE(answer);
  recovery.Query("rbbz-load/recovery/starting", &answer); CHECK_TRUE(answer);
  recovery.menu_ready = false;
  recovery.Query("rbbz-load/recovery/popup", &answer); CHECK_FALSE(answer);
  recovery.menu_ready = true;
  recovery.Query("rbbz-load/recovery/popup", &answer); CHECK_TRUE(answer);
  recovery.Query("rbbz-load/recovery/graphics", &answer); CHECK_TRUE(answer);
  recovery.Query("rbbz-load/recovery/popup", &answer); CHECK_FALSE(answer);
  recovery.Query("rbbz-load/recovery/active", &answer); CHECK_FALSE(answer);
  recovery.Query("rbbz-load/recovery/timeout30", &answer); CHECK_FALSE(answer);
  recovery.Query("rbbz-load/recovery/timeout60", &answer); CHECK_FALSE(answer);
  TestSafeProfileDefaultsAndRestore();
  TestResolutionProfileCrashRecovery();
  TestXboxPerformancePlusRecovery();
  TestMobileOrientationRecovery();
  BeginCase("iOS profiles use ten device-relative heights with a true native endpoint");
  for (const auto native : {DisplayMode{1206,2622}, {2622,1206}, {2048,2732}, {1080,2400}}) {
    Service service({}, schema::SettingsForRelease(schema::HostPlatform::kIOS, "test"));
    service.Boot(nullptr, {}, nullptr);
    CapabilitySnapshot caps; caps.primary_display_size = native;
    service.SetCapabilities(caps);
    for (const auto orientation : {"portrait", "landscape"}) {
      const bool portrait = orientation == std::string_view("portrait");
      const auto landscape = DeviceProfileSource(native, false);
      service.SetMobileDrawableSize(portrait ? DisplayMode{landscape.height, landscape.width} : landscape);
      const auto choices = DeviceRenderScaleChoices(native, portrait);
      CHECK_EQ(choices.size(), 10u);
      CHECK_TRUE(choices.front().token == "720");
      CHECK_TRUE(choices.back().token == "10");
      CHECK_TRUE(choices.back().label.starts_with("1.0 ("));
      int previous = 0;
      for (const auto& choice : choices) {
        const int value = std::stoi(choice.token);
        const auto pixels = service.RenderScalePixels(SettingId::kInterfaceRenderScale, value);
        CHECK_TRUE(pixels.height > previous);
        previous = pixels.height;
        CHECK_TRUE(choice.label.size() + std::string("Gameplay: ").size() <= 28);
      }
      const auto source = DeviceProfileSource(native, portrait);
      for (const auto id : {SettingId::kInterfaceRenderScale, SettingId::kGameplayRenderScale}) {
        CHECK_TRUE(IsSize(service.RenderScalePixels(id, 10), source.width, source.height));
        CHECK_EQ(service.RenderScalePixels(id, 720).height, 720);
      }
      CHECK_TRUE(IsSize(DeviceRenderScalePixels(native, portrait, 10), source.width, source.height));
      CHECK_EQ(DeviceRenderScalePixels(native, portrait, 720).height, 720);
      CHECK_EQ(RecommendedDeviceRenderScale(native, portrait, {}), 720);
      CHECK_EQ(SelectedResolutionProfileDrawScale(DeviceRenderScalePixels(native, portrait, 720),
                                                  DeviceRenderScalePixels(native, portrait, 720)), 1);
      CHECK_TRUE(service.DescriptorFor(SettingId::kInterfaceRenderScale)->strategy == ApplicationStrategy::kHot);
      CHECK_EQ(service.DescriptorFor(SettingId::kGameplayRenderScale)->choices.size(), choices.size());
      CHECK_TRUE(service.DescriptorFor(SettingId::kGameplayRenderScale)->choices.front().token == choices.front().token);
    }
  }
  BeginCase("small displays collapse the scale wheel and legacy fractional requests remain readable");
  CHECK_EQ(DeviceRenderScaleChoices({1280,720}, false).size(), 1u);
  CHECK_EQ(DeviceRenderScaleChoices({1024,600}, false).size(), 1u);
  CHECK_EQ(DeviceRenderScalePixels({1024,600}, false, 720).height, 600);
  CHECK_EQ(ReconcileDeviceRenderScale(10, {1206,2622}, true), 10);
  const auto recommended = RecommendedDeviceRenderScale({1206,2622}, true, {1920,1080});
  const auto recommended_pixels = DeviceRenderScalePixels({1206,2622}, true, recommended);
  CHECK_TRUE(recommended_pixels.width <= 1920 && recommended_pixels.height <= 1080);
  CHECK_TRUE(RecommendedProfileResolution(ProfileResolutionChoices({2560,1080}), {1920,1080}) == "1707x720");
  const auto old = ReconcileDeviceRenderScale(5, {1206,2622}, true);
  CHECK_TRUE(old >= 720 && old < 2622);
  CHECK_TRUE(DeviceRenderScalePixels({1206,2622}, true, old).height <= 1311);
  BeginCase("backend capacity follows both selected profiles, not the display ceiling");
  CHECK_EQ(SelectedResolutionProfileDrawScale({1280,720}, {1280,720}), 1);
  CHECK_EQ(SelectedResolutionProfileDrawScale({1280,720}, {1920,1080}), 2);
  CHECK_EQ(SelectedResolutionProfileDrawScale({3840,2160}, {1280,720}), 3);
  const auto oversized_native = DeviceRenderScalePixels({4320,7680}, true, 10);
  const auto oversized_scale = SelectedResolutionProfileDrawScale(oversized_native, oversized_native);
  CHECK_TRUE(oversized_scale > 7);
  CHECK_FALSE(ProfileGuestFrame(oversized_native, oversized_scale).supported);
  BeginCase("device scale 1.0 retains native portrait pixels after the landscape source is cropped");
  for (const auto native : {DisplayMode{1206, 2622}, {2622, 1206}, {1179, 2556},
                            {2048, 2732}, {1080, 2400}}) {
    Service service({}, schema::SettingsForRelease(schema::HostPlatform::kAndroid, "test"));
    service.Boot(nullptr, {}, nullptr);
    CapabilitySnapshot caps; caps.primary_display_size = native;
    service.SetCapabilities(caps);
    const int multiplier = ResolutionProfileDrawScale(native, true, true, false);
    for (int tenths = 5; tenths <= 10; ++tenths) {
      const auto frame = ProfileGuestFrame(service.RenderScalePixels(SettingId::kInterfaceRenderScale, tenths),
                                            multiplier);
      CHECK_TRUE(frame.supported);
      const auto source = frame.guest_size;
      const int crop_width = int(std::lround(double(source.height) * source.height / source.width));
      const auto selected_pixels = service.RenderScalePixels(SettingId::kInterfaceRenderScale, tenths);
      const auto native_source = DeviceProfileSource(native, true);
      const double ratio = double(selected_pixels.height) / native_source.height;
      const DisplayMode physical{int(std::lround(std::min(native.width, native.height) * ratio)),
                                 int(std::lround(std::max(native.width, native.height) * ratio))};
      CHECK_TRUE(std::abs(crop_width * multiplier - physical.width) <= 2 * multiplier);
      CHECK_TRUE(std::abs(source.height * multiplier - physical.height) <= multiplier / 2);
    }
    // Mixed orientations share one fixed backend multiplier. A landscape
    // gameplay profile still fills the display at its native dimensions.
    service.store().document().values[SettingId::kGameplayOrientation] = EnumV("landscape");
    const auto landscape = service.RenderScalePixels(SettingId::kGameplayRenderScale, 10);
    CHECK_TRUE(IsSize(landscape, std::max(native.width, native.height), std::min(native.width, native.height)));
    CHECK_TRUE(ProfileGuestFrame(landscape, multiplier).supported);
    CHECK_EQ(ResolutionProfileDrawScale(native, true, false, true), multiplier);
    service.SetBootValues({{SettingId::kInterfaceOrientation, EnumV("landscape")}},
                           "settings.graphics.recovered_from_failure");
    CHECK_TRUE(IsSize(service.RenderScalePixels(SettingId::kInterfaceRenderScale, 10),
                      landscape.width, landscape.height));
  }
  BeginCase("mobile preview render scales retain a 437:201 source on ultrawide monitors");
  for (const auto native : {DisplayMode{2560, 1080}, {3440, 1440}, {5120, 1440}}) {
    Service service({}, schema::SettingsForRelease(schema::HostPlatform::kWindows, "test", {}, true));
    service.Boot(nullptr, {}, nullptr);
    CapabilitySnapshot caps;
    caps.primary_display_size = native;
    service.SetCapabilities(caps);
    const int draw_scale = std::max((native.width + 1919) / 1920, (native.height + 719) / 720);
    for (const auto& choice : service.DescriptorFor(SettingId::kInterfaceRenderScale)->choices) {
      const int tenths = std::stoi(choice.token);
      const auto pixels = service.RenderScalePixels(SettingId::kInterfaceRenderScale, tenths);
      const auto frame = ProfileGuestFrame(pixels, draw_scale);
      CHECK_TRUE(frame.supported);
      CHECK_TRUE(std::abs(frame.guest_size.width * 201 - frame.guest_size.height * 437) <= 437);
    }
  }
  TestProfileResolveTextures();
  TestProfileTextureUsers();
  TestSafeResolutionProfiles();
  TestProfileResolutionChoices();
  BeginCase("desktop window orientation follows drawable dimensions and retains the resolution ceiling");
  const auto landscape_window = PlanDesktopWindowFrame({2560,1440}, {1200,800}, 2);
  CHECK_TRUE(landscape_window.target.supported);
  CHECK_TRUE(IsSize(landscape_window.target.guest_size,1280,720));
  const auto portrait_window = PlanDesktopWindowFrame({2560,1440}, {480,800}, 2);
  CHECK_TRUE(portrait_window.target.supported);
  CHECK_TRUE(IsSize(portrait_window.target.guest_size,432,720));
  CHECK_EQ(portrait_window.projection_source_width,1280u);
  const auto adaptive_portrait = PlanDesktopWindowFrame({1280,720}, {480,800}, 2);
  CHECK_TRUE(IsSize(adaptive_portrait.target.guest_size,216,360));
  const auto portrait_monitor = PlanDesktopWindowFrame({1080,1920}, {1080,1920}, 3);
  CHECK_TRUE(IsSize(portrait_monitor.target.guest_size,360,640));
  CHECK_TRUE(!PlanDesktopWindowFrame({1920,1080}, {0,0}, 2).target.supported);
  BeginCase("desktop adaptive tiers preserve aspect, ceiling and the 720p floor");
  CHECK_TRUE(DesktopResolutionTiers({1280,720}) == std::vector<int>{720});
  CHECK_TRUE(DesktopResolutionTiers({1024,600}) == std::vector<int>{600});
  CHECK_TRUE(DesktopResolutionTiers({2560,1080}) == (std::vector<int>{720,810,900,990,1080}));
  CHECK_TRUE(DesktopResolutionTiers({2250,1000}).back() == 1000);
  CHECK_TRUE(IsSize(DesktopResolutionAtTier({2560,1080},720),1707,720));
  CHECK_TRUE(IsSize(DesktopResolutionAtTier({2560,1080},1440),2560,1080));
  CHECK_TRUE(IsSize(DesktopResolutionAtTier({1024,600},720),1024,600));
  TestProfileAspectService();
  BeginCase("desktop profile resolution tokens retain precise native dimensions");
  const auto ultrawide_profiles = ProfileResolutionChoices({2560,1080});
  CHECK_TRUE(ultrawide_profiles.front().token == "native");
  CHECK_TRUE(ultrawide_profiles.front().label == "2560x1080");
  CHECK_TRUE(ultrawide_profiles[1].token == "2133x900");
  CHECK_TRUE(ultrawide_profiles.back().token == "1707x720");
  CHECK_TRUE(ProfileResolutionChoices({2880,1800})[1].token == "2304x1440");
  BeginCase("Force 16:9 fits the display and converts saved quality tiers");
  const auto forced_basis = ProfileDisplayBasis({2560,1080}, true);
  CHECK_TRUE(IsSize(forced_basis, 1920,1080));
  const auto forced_choices = ProfileResolutionChoices(forced_basis);
  CHECK_TRUE(forced_choices.front().label == "1920x1080");
  CHECK_TRUE(forced_choices.back().token == "1280x720");
  CHECK_TRUE(IsSize(ProfileDisplayBasis({1920,1200}, true),1920,1080));
  CHECK_TRUE(IsSize(ProfileDisplayBasis({1600,1200}, true),1600,900));
  CHECK_TRUE(ReconcileProfileResolutionToken("1707x720", forced_choices) == "1280x720");
  CHECK_TRUE(ReconcileProfileResolutionToken("2133x900", forced_choices) == "1600x900");
  CHECK_TRUE(ReconcileProfileResolutionToken("1280x720", ultrawide_profiles) == "1707x720");
  CHECK_TRUE(ReconcileProfileResolutionToken("1920x1080", ultrawide_profiles) == "native");
  CHECK_TRUE(ReconcileProfileResolutionToken("native", forced_choices) == "native");
  CHECK_TRUE(ReconcileProfileResolutionToken("bad", forced_choices) == "native");
  CHECK_TRUE(IsSize(ProfileResolution("native", {2560,1080}),2560,1080));
  CHECK_TRUE(IsSize(ProfileResolution("1600x900", {2560,1080}),1600,900));
  CHECK_TRUE(IsSize(ProfileResolution("1600x900junk", {2560,1080}),0,0));
  CHECK_TRUE(IsSize(DeviceRenderScalePixels({2622,1206},false,10),2622,1206));
  CHECK_TRUE(IsSize(DeviceRenderScalePixels({2622,1206},false,720),1565,720));
  CHECK_TRUE(IsSize(ProfileGuestFrame({1920,1080},2).guest_size,960,540));
  CHECK_TRUE(IsSize(ProfileGuestFrame({1280,720},2).guest_size,640,360));
  CHECK_TRUE(IsSize(ProfileGuestFrame({3440,1440},2).guest_size,1720,720));
  CHECK_EQ(ProfileTileExtent(1720), 864);
  CHECK_EQ(ProfileTileExtent(1311), 672);
  CHECK_FALSE(ProfileGuestFrame({7680,4320},1).supported);
  CHECK_TRUE(ProfileGuestFrame(ProfileDisplayBasis({5120,1440}, true), 2).supported);
  CHECK_FALSE(ProfileGuestFrame(ProfileDisplayBasis({5120,1440}, false), 2).supported);
  for (auto platform : {schema::HostPlatform::kWindows, schema::HostPlatform::kLinux,
                        schema::HostPlatform::kMacOS, schema::HostPlatform::kIOS,
                        schema::HostPlatform::kAndroid}) {
    CapabilitySnapshot caps; caps.primary_display_size = {2560,1440}; caps.logical_processors = 12;
    const auto rows = schema::BuildDescriptors(caps, schema::SettingsForRelease(platform,"test"));
    for (const auto& row : rows) {
      if (row.id == SettingId::kDlcScanThreads) CHECK_EQ(row.compiled_default.integer,12);
      if (row.id == SettingId::kLoadGuard) CHECK_TRUE(row.compiled_default.text == "60s");
      if (row.id == SettingId::kOrientation) CHECK_TRUE(row.availability == Availability::kHidden);
      if (row.id == SettingId::kInterfaceOrientation || row.id == SettingId::kGameplayOrientation) {
        CHECK_TRUE(row.availability == Availability::kHidden);
        CHECK_TRUE(row.strategy == ApplicationStrategy::kRestart);
      }
      if (row.id == SettingId::kSettingsLabelSize) CHECK_TRUE(row.compiled_default.text == "big");
      if (row.id == SettingId::kInterfaceResolution || row.id == SettingId::kGameplayResolution) {
        CHECK_TRUE(row.compiled_default.text == (schema::IsMobile(platform) ? "1280x720" : "native"));
        CHECK_EQ(row.availability == Availability::kHidden, schema::IsMobile(platform));
      }
      if (row.id == SettingId::kInterfaceRenderScale || row.id == SettingId::kGameplayRenderScale) {
        CHECK_EQ(row.compiled_default.integer,720);
        CHECK_TRUE(row.availability == Availability::kHidden);
      }
    }
  }
  BeginCase("iOS Auto uses the device's proportions at 1x");
  auto mobile_limits = TitleRenderPath();
  mobile_limits.scales = {1};
  const auto iphone = PlanRenderSettings(mobile_limits, {2622, 1206}, "auto", 1);
  CHECK_TRUE(iphone.supported);
  CHECK_TRUE(IsSize(iphone.guest_size, 1568, 720));
  CHECK_EQ(iphone.draw_scale, 1);
  const auto ipad = PlanRenderSettings(mobile_limits, {2732, 2048}, "auto", 1);
  CHECK_TRUE(ipad.supported);
  CHECK_TRUE(IsSize(ipad.guest_size, 960, 720));
  BeginCase("iOS recovery cannot stretch a desktop safe/last-good layout across the phone");
  const auto ios = schema::SettingsForRelease(schema::HostPlatform::kIOS, "test");
  for (const auto shape : {"16:9", "32:9"}) {
    GraphicsValues recovered{{SettingId::kAspectRatio, EnumV(shape)},
                             {SettingId::kRenderScale, EnumV("3x")},
                             {SettingId::kRenderer, EnumV("d3d12")},
                             {SettingId::kInterfaceOrientation, EnumV("portrait")},
                             {SettingId::kGameplayOrientation, EnumV("landscape")},
                             {SettingId::kResolution, ResolutionV(1280, 720)},
                             {SettingId::kAntiAliasing, EnumV("none")}};
    ApplyReleaseGraphicsRules(recovered, ios);
    CHECK_TRUE(recovered.at(SettingId::kAspectRatio).text == "auto");
    CHECK_TRUE(recovered.at(SettingId::kRenderScale).text == "1x");
    CHECK_TRUE(recovered.at(SettingId::kRenderer).text == "vulkan");
    CHECK_TRUE(recovered.at(SettingId::kAntiAliasing).text == "none");
    CHECK_FALSE(recovered.contains(SettingId::kInterfaceOrientation));
    CHECK_FALSE(recovered.contains(SettingId::kGameplayOrientation));
    const auto plan = PlanRenderSettings(mobile_limits, {2622,1206},
        recovered.at(SettingId::kAspectRatio).text, 1);
    CHECK_TRUE(plan.supported);
    CHECK_TRUE(IsSize(plan.guest_size, 1568,720));
  }
  GraphicsValues desktop{{SettingId::kAspectRatio, EnumV("16:9")},
                          {SettingId::kRenderScale, EnumV("1x")}};
  ApplyReleaseGraphicsRules(desktop, schema::SettingsForRelease(schema::HostPlatform::kWindows, "test"));
  CHECK_TRUE(desktop.at(SettingId::kAspectRatio).text == "16:9");
  TestAspectAndRenderScale();
  TestRenderPathSizes();
  TestSupportedResolutions();
  TestAutoResolutionBounds();
  TestBuildSnapshot();
  TestLogicalProcessors();
  TestDisplayReconnection();
  TestReconcileResolution();
  TestReconcileRenderer();
  TestReconcileAntiAliasing();
  TestReconcileFiltering();
  TestRendererChangeInsideEdit();
  TestGuestScreenPlan();
  TestFirstRun();
  TestRecovery();
  TestGraphicsBootJournal();
  TestServiceIntegration();
  return Finish();
}
