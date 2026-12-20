// SPDX-License-Identifier: GPL-2.0-only
// rb_blitz - ReXGlue Recompiled Project
//
// The service in src/settings/service.h. Requested, effective and pending are three separate
// values on purpose (contracts §5.2): a temporarily disconnected monitor must not erase a
// valid manual request, an explicit CLI override must show its true effective value, and an
// overridden row is refused rather than saved into something that cannot take effect.
//
// Revision rule (§6.1): `revision_` advances only when a commit becomes durable. A failed,
// partial or no-op commit does not advance it, and a transaction based on a stale revision is
// refused, so the UI re-snapshots instead of writing over a change it never saw.

#include "settings/service.h"

#include <algorithm>
#include <string>
#include <utility>
#include <charconv>

#include "settings/cvars.h"
#include "settings/schema.h"
#include "settings/resolution_profiles.h"
#include "fs/atomic_file.h"

namespace rb_blitz::settings {

using rb_blitz::profile::Profile;

namespace {

std::string ResolutionToken(const Value& value) {
  if (IsAutoResolution(value)) return "auto";
  return std::to_string(value.width) + "x" + std::to_string(value.height);
}

std::string JournalValue(const Value& value) {
  switch (value.kind) {
    case ValueKind::kBool: return value.boolean ? "true" : "false";
    case ValueKind::kInt: return std::to_string(value.integer);
    case ValueKind::kResolution: return ResolutionToken(value);
    default: return value.text;
  }
}

void JournalSet(toml::Document& document, std::string_view section, SettingId id,
                const Value& value) {
  document.Set(section, std::to_string(static_cast<int>(id)),
               value.kind == ValueKind::kNone ? toml::RenderBasic("absent")
               : value.kind == ValueKind::kList ? toml::RenderStringList(value.list)
                                              : toml::RenderBasic(JournalValue(value)));
}

bool JournalRead(const toml::Document& document, std::string_view section,
                 const std::vector<Descriptor>& descriptors, std::map<SettingId, Value>* values) {
  for (const auto& key : document.Keys(section)) {
    int raw = -1;
    const auto parsed = std::from_chars(key.data(), key.data() + key.size(), raw);
    if (parsed.ec != std::errc{} || parsed.ptr != key.data() + key.size()) return false;
    const Descriptor* descriptor = nullptr;
    for (const auto& candidate : descriptors) {
      if (static_cast<int>(candidate.id) == raw) descriptor = &candidate;
    }
    // An action row carries no value at all, so it is not something the journal can hold.
    if (!descriptor || descriptor->widget == WidgetKind::kAction) return false;
    const auto item = document.Get(section, key);
    Value value;
    value.kind = descriptor->value_kind;
    if (item.scalar && item.value == "absent") {
      (*values)[descriptor->id] = Value{};
      continue;
    }
    if (value.kind == ValueKind::kList) {
      if (!item.list_ok) return false;
      value.list = item.list;
    } else {
      if (!item.scalar) return false;
      switch (value.kind) {
        case ValueKind::kBool:
          if (!toml::ParseBareBool(item.value, &value.boolean)) return false;
          break;
        case ValueKind::kInt: {
          int64_t number = 0;
          if (!toml::ParseBareInt(item.value, &number) || number < INT32_MIN || number > INT32_MAX)
            return false;
          value.integer = static_cast<int32_t>(number);
          break;
        }
        case ValueKind::kResolution: {
          if (item.value == "auto") break;
          const auto separator = item.value.find('x');
          int64_t width = 0, height = 0;
          if (separator == std::string::npos ||
              !toml::ParseBareInt(item.value.substr(0, separator), &width) ||
              !toml::ParseBareInt(item.value.substr(separator + 1), &height) ||
              width <= 0 || height <= 0 || width > INT32_MAX || height > INT32_MAX) return false;
          value.width = static_cast<int32_t>(width);
          value.height = static_cast<int32_t>(height);
          break;
        }
        default: value.text = item.value; break;
      }
    }
    (*values)[descriptor->id] = std::move(value);
  }
  return true;
}

}  // namespace

bool IsProviderFileRow(SettingId id) {
  const schema::SchemaRow* row = schema::FindRow(id);
  if (row == nullptr || row->descriptor.provider != Provider::kUltimate) {
    return false;
  }
  return !row->storage.persisted();
}

ValidationResult Reconciler::Validate(SettingId id, const Descriptor& descriptor, const Value& value,
                                      const CapabilitySnapshot& caps) const {
  (void)id;
  (void)caps;
  const bool enum_like = descriptor.value_kind == ValueKind::kEnum ||
                         descriptor.value_kind == ValueKind::kString;
  const bool value_enum_like = value.kind == ValueKind::kEnum || value.kind == ValueKind::kString;
  if (value.kind != descriptor.value_kind && !(enum_like && value_enum_like)) {
    return ValidationResult{false, "settings.invalid_kind"};
  }
  if (!descriptor.choices.empty()) {
    std::string wanted;
    if (value.kind == ValueKind::kResolution) {
      wanted = ResolutionToken(value);
    } else if (value.kind == ValueKind::kInt) {
      wanted = std::to_string(value.integer);
    } else if (value_enum_like) {
      wanted = value.text;
    } else {
      return ValidationResult{true, ""};
    }
    for (const Choice& choice : descriptor.choices) {
      if (choice.token == wanted) {
        return ValidationResult{true, ""};
      }
    }
    return ValidationResult{false, "settings.invalid_choice"};
  }
  return ValidationResult{true, ""};
}

Reconciliation Reconciler::Reconcile(SettingId id, const Descriptor& descriptor,
                                     const Value& requested, const CapabilitySnapshot& caps) const {
  (void)id;
  (void)descriptor;
  (void)caps;
  Reconciliation result;
  result.effective = requested;
  return result;
}

Service::Service(StorePaths paths, schema::ReleaseSettings release)
    : paths_(std::move(paths)), release_(std::move(release)), store_(paths_) {
  RefreshDescriptors();
}

Service::~Service() = default;

DocumentStatus Service::Boot(const Profile* legacy, const PathEntry& existing_paths,
                             MigrationResult* migration, bool legacy_usable) {
  application_records_.clear();
  boot_effective_.clear();
  boot_corrections_.clear();
  boot_correction_reasons_.clear();
  load_status_ = store_.Load().status;
  mobile_hud_defaults_applied_ = false;
  if (legacy != nullptr) {
    MigrationOptions options;
    options.legacy_usable = legacy_usable;
    const MigrationResult result = Migrate(*legacy, store_, existing_paths, options);
    if (migration != nullptr) {
      *migration = result;
    }
  }
  if (load_status_ == DocumentStatus::kOk) {
    constexpr auto mode_id = SettingId::kMobileRenderScaleMode;
    const auto& values = store_.document().values;
    const auto mode = values.find(mode_id);
    const auto& origins = store_.document().origins;
    const auto origin = origins.find(mode_id);
    const bool automatic_quality = mode != values.end() && mode->second.text == "quality" &&
        origin != origins.end() && origin->second == Origin::kAutomatic;
    if (automatic_quality || (schema::IsMobile(release_.platform) &&
        mode != values.end() && mode->second.text == "manual")) {
      store_.MarkChanged(mode_id, DescriptorFor(mode_id)->compiled_default, Origin::kAutomatic);
    } else if (release_.mobile_preview && mode == values.end() &&
               (values.contains(SettingId::kInterfaceRenderScale) ||
                values.contains(SettingId::kGameplayRenderScale))) {
      store_.MarkChanged(mode_id, DescriptorFor(mode_id)->compiled_default, Origin::kManual);
    }
  }
  const auto force = store_.document().values.find(SettingId::kForce16By9);
  force_16_by_9_ = !schema::UsesDeviceRenderScale(release_) &&
      force != store_.document().values.end() && force->second.kind == ValueKind::kBool &&
      force->second.boolean;
  RefreshDescriptors();
  return load_status_;
}

DisplayMode Service::ResolutionProfileDisplay(std::optional<bool> force_16_by_9) const {
  if (release_.platform == schema::HostPlatform::kXbox) return kXboxRenderScaleBasis;
  const auto drawable = capabilities_.mobile_drawable_size;
  if (schema::UsesMobileWindowOrientation(release_) && drawable.width > 0 && drawable.height > 0)
    return MobileModeDisplayBasis(drawable);
  if (release_.mobile_preview) return MobilePreviewDisplayBasis(capabilities_.primary_display_size);
  if (schema::IsMobile(release_.platform)) return MobileModeDisplayBasis(capabilities_.primary_display_size);
  return ProfileDisplayBasis(capabilities_.primary_display_size, force_16_by_9.value_or(force_16_by_9_));
}

void Service::SetResolutionProfileAspect(bool force_16_by_9) {
  const bool use_16_by_9 = !schema::UsesDeviceRenderScale(release_) && force_16_by_9;
  if (force_16_by_9_ == use_16_by_9) return;
  force_16_by_9_ = use_16_by_9;
  RefreshDescriptors();
}

DisplayMode Service::RenderScalePixels(SettingId /*id*/, int value) const {
  return DeviceRenderScalePixels(ResolutionProfileDisplay(), MobileWindowPortrait(), value);
}

bool Service::MobileWindowPortrait() const {
  const auto size = capabilities_.mobile_drawable_size;
  return schema::UsesMobileWindowOrientation(release_) && size.width > 0 && size.width < size.height;
}

bool Service::WindowManagedOrientationPreference(SettingId id) const {
  return schema::UsesMobileWindowOrientation(release_) && schema::IsOrientationPreference(id);
}

void Service::RefreshDescriptors() {
  descriptors_ = schema::BuildDescriptors(capabilities_, release_);
  for (auto& descriptor : descriptors_) {
    const auto it = provider_choices_.find(descriptor.id);
    if (it != provider_choices_.end()) descriptor.choices = it->second;
    if (release_.platform != schema::HostPlatform::kXbox &&
        (descriptor.id == SettingId::kInterfaceRenderScale ||
         descriptor.id == SettingId::kGameplayRenderScale)) {
      const bool portrait = MobileWindowPortrait();
      descriptor.choices = DeviceRenderScaleChoices(ResolutionProfileDisplay(), portrait);
      descriptor.compiled_default.kind = ValueKind::kInt;
      descriptor.compiled_default.integer = RecommendedDeviceRenderScale(ResolutionProfileDisplay(), portrait,
          capabilities_.verified_sustainable_resolution);
    }
    if (!schema::UsesDeviceRenderScale(release_) &&
        (descriptor.id == SettingId::kInterfaceResolution ||
         descriptor.id == SettingId::kGameplayResolution))
    {
      descriptor.choices = ProfileResolutionChoices(ResolutionProfileDisplay());
      descriptor.compiled_default.text = RecommendedProfileResolution(descriptor.choices,
          capabilities_.verified_sustainable_resolution);
    }
  }
}

void Service::SetProviderChoices(std::map<SettingId, std::vector<Choice>> choices) {
  provider_choices_ = std::move(choices);
  RefreshDescriptors();
}

void Service::SetCapabilities(CapabilitySnapshot capabilities) {
  if (capabilities.mobile_drawable_size.width <= 0 || capabilities.mobile_drawable_size.height <= 0)
    capabilities.mobile_drawable_size = capabilities_.mobile_drawable_size;
  capabilities_ = std::move(capabilities);
  capability_revision_ = capabilities_.revision;
  RefreshDescriptors();
  if (!capabilities_set_) {
    capabilities_set_ = true;
    boot_effective_.clear();
    for (const Descriptor& descriptor : descriptors_) {
      bool corrected = false;
      std::string reason;
      boot_effective_[descriptor.id] =
          ReconcileEffective(descriptor, RequestedValue(descriptor.id), &corrected, &reason);
    }
  }
}

void Service::SetMobileDrawableSize(DisplayMode size) {
  const auto current = capabilities_.mobile_drawable_size;
  if (!schema::UsesMobileWindowOrientation(release_) || size.width <= 0 || size.height <= 0 ||
      (current.width == size.width && current.height == size.height))
    return;
  capabilities_.mobile_drawable_size = size;
  RefreshDescriptors();
}

void Service::SetReconciler(const Reconciler* reconciler) { reconciler_ = reconciler; }

void Service::SetProviderSink(ProviderSink* sink) {
  provider_ = sink;
  if (sink != nullptr) {
    SetProviderValues(sink->ReadValues());
    rb_blitz::fs::FileLock lock;
    std::string recovery_reason;
    if (lock.Acquire(JournalPath(), &recovery_error_)) {
      // The attempt is made once here so the boot log can name the state; the journal is *not*
      // parked yet, because a reason like "the provider is not compatible" can still be cured by
      // a later run. The first save that finds it uncompletable does park it (see Commit).
      if (!RecoverCommit(&recovery_reason)) {
        recovery_error_ = recovery_reason + "; the next save will set the journal aside";
      }
    }
  }
}

std::string Service::TakeRecoveryNote() { return std::exchange(recovery_error_, std::string()); }

void Service::SetProviderValues(std::map<SettingId, Value> values) {
  provider_values_ = std::move(values);
}

void Service::SetProviderDefaults(std::map<SettingId, Value> values) {
  provider_defaults_ = std::move(values);
}

CommitResult Service::ApplyFirstBootMobileHudDefaults() {
  if (!schema::IsMobile(release_) || load_status_ != DocumentStatus::kMissing ||
      mobile_hud_defaults_applied_ || txn_ || !provider_ ||
      provider_->Readiness() != ProviderReadiness::kCompatible) return {};
  const auto edit = BeginEdit(revision_);
  Value hidden;
  hidden.kind = ValueKind::kBool;
  hidden.boolean = false;
  for (const auto id : {SettingId::kHideHud, SettingId::kGoldProgress, SettingId::kShowPb,
                        SettingId::kProgressBar, SettingId::kShowTimer, SettingId::kShowSteak,
                        SettingId::kInputViewer}) {
    if (IsOverridden(id)) continue;
    pending_[id] = hidden;
  }
  // Like Restore defaults, initialization can update a compatible installed
  // provider while the base-game target is active. Commit still validates it.
  pending_defaults_ = true;
  pending_capability_revision_ = capability_revision_;
  auto result = Commit(edit);
  mobile_hud_defaults_applied_ = result.status == CommitStatus::kSaved ||
                                 result.status == CommitStatus::kNoChanges;
  if (!mobile_hud_defaults_applied_) Cancel(edit);
  return result;
}

void Service::SetOverrides(std::map<SettingId, Value> values, std::map<SettingId, Source> sources) {
  std::erase_if(values, [&](const auto& entry) { return WindowManagedOrientationPreference(entry.first); });
  std::erase_if(sources, [&](const auto& entry) { return WindowManagedOrientationPreference(entry.first); });
  for (const auto& [id, rule] : release_.rules) {
    if (rule.fixed_default) {
      const auto it = values.find(id);
      const Descriptor* descriptor = DescriptorFor(id);
      if (it != values.end() && descriptor != nullptr &&
          !ValueEquals(it->second, descriptor->compiled_default)) {
        values.erase(it);
        sources.erase(id);
      }
    }
  }
  external_ = std::move(values);
  external_source_ = std::move(sources);
}

void Service::SetBootValues(std::map<SettingId, Value> values, std::string reason) {
  if (const auto force = values.find(SettingId::kForce16By9);
      force != values.end() && force->second.kind == ValueKind::kBool) {
    SetResolutionProfileAspect(force->second.boolean);
  }
  for (auto& [id, value] : values) {
    if (WindowManagedOrientationPreference(id)) continue;
    boot_corrections_[id] = value;
    boot_effective_[id] = std::move(value);
    boot_correction_reasons_[id] = reason;
  }
  RefreshDescriptors();
}

void Service::SetMenuRows(std::vector<Choice> rows) {
  schema::SetMenuRows(std::move(rows));
  RefreshDescriptors();
}

void Service::RefreshControllerSchemes() { RefreshDescriptors(); }

const Descriptor* Service::DescriptorFor(SettingId id) const {
  for (const Descriptor& descriptor : descriptors_) {
    if (descriptor.id == id) {
      return &descriptor;
    }
  }
  return nullptr;
}

Value Service::RequestedValue(SettingId id) const {
  const Descriptor* descriptor = DescriptorFor(id);
  if (descriptor == nullptr) {
    return Value{};
  }
  if (const auto it = store_.document().values.find(id);
      it != store_.document().values.end()) {
    return it->second;
  }
  if (descriptor->provider == Provider::kUltimate) {
    if (const auto it = provider_values_.find(id); it != provider_values_.end()) {
      return it->second;
    }
  }
  if (id == SettingId::kNotePrecision) {
    const Value* legacy = CommittedProviderValue(SettingId::kPrecisionMode);
    if (legacy && legacy->boolean) {
      Value value = descriptor->compiled_default;
      value.text = "precise";
      return value;
    }
  }
  return descriptor->compiled_default;
}

const Value* Service::CommittedProviderValue(SettingId id) const {
  const Descriptor* descriptor = DescriptorFor(id);
  if (descriptor == nullptr || descriptor->provider != Provider::kUltimate) return nullptr;
  const auto found = provider_values_.find(id);
  return found == provider_values_.end() ? nullptr : &found->second;
}

Source Service::SourceFor(SettingId id, bool provider_row) const {
  if (external_source_.count(id) != 0) {
    return external_source_.at(id);
  }
  if (store_.document().values.count(id) != 0) {
    const auto origin = store_.document().origins.find(id);
    return origin != store_.document().origins.end() && origin->second == Origin::kAutomatic
               ? Source::kRecommendedFirstRun : Source::kSettingsFile;
  }
  if (provider_row ||
      (id == SettingId::kNotePrecision && provider_values_.contains(SettingId::kPrecisionMode))) {
    return Source::kProvider;
  }
  if (const auto origin = store_.document().origins.find(id);
      origin != store_.document().origins.end() && origin->second == Origin::kAutomatic) {
    return Source::kRecommendedFirstRun;
  }
  return Source::kCompiledDefault;
}

Value Service::ReconcileEffective(const Descriptor& descriptor, const Value& requested,
                                  bool* corrected, std::string* correction_reason_key) const {
  if (WindowManagedOrientationPreference(descriptor.id)) return {};
  if (const auto rule = release_.rules.find(descriptor.id); rule != release_.rules.end()) {
    bool use_default = rule->second.fixed_default;
    if (rule->second.choices && !use_default &&
        (requested.kind == ValueKind::kEnum || requested.kind == ValueKind::kString)) {
      use_default = std::none_of(rule->second.choices->begin(), rule->second.choices->end(),
                                [&](const Choice& choice) { return choice.token == requested.text; });
    }
    if (use_default) {
      if (corrected) *corrected = !ValueEquals(requested, descriptor.compiled_default);
      if (correction_reason_key) *correction_reason_key = "settings.release_choice_unavailable";
      return descriptor.compiled_default;
    }
  }
  if (const auto it = boot_corrections_.find(descriptor.id); it != boot_corrections_.end()) {
    if (corrected) *corrected = !ValueEquals(it->second, requested);
    if (correction_reason_key) *correction_reason_key = boot_correction_reasons_.at(descriptor.id);
    return it->second;
  }
  if (descriptor.id == SettingId::kMobileRenderScaleMode && requested.text == "quality" &&
      std::none_of(descriptor.choices.begin(), descriptor.choices.end(),
                   [](const Choice& choice) { return choice.token == "quality"; })) {
    Value fallback = requested;
    fallback.text = "performance";
    if (corrected) *corrected = true;
    if (correction_reason_key) *correction_reason_key = "settings.graphics.quality_for_device";
    return fallback;
  }
  const Reconciler* reconciler = reconciler_ != nullptr ? reconciler_ : &default_reconciler_;
  Value compatible = requested;
  bool profile_corrected = false;
  if (!schema::UsesDeviceRenderScale(release_) &&
      (descriptor.id == SettingId::kInterfaceResolution ||
       descriptor.id == SettingId::kGameplayResolution)) {
    compatible.kind = ValueKind::kEnum;
    compatible.text = ReconcileProfileResolutionToken(requested.text, descriptor.choices);
    profile_corrected = !ValueEquals(compatible, requested);
  }
  if (descriptor.id == SettingId::kInterfaceRenderScale || descriptor.id == SettingId::kGameplayRenderScale) {
    compatible.integer = release_.platform == schema::HostPlatform::kXbox
        ? ReconcileXboxRenderScale(int(requested.integer), capabilities_.primary_display_size)
        : ReconcileDeviceRenderScale(int(requested.integer), ResolutionProfileDisplay(), MobileWindowPortrait());
    profile_corrected = !ValueEquals(compatible, requested);
  }
  const Reconciliation result =
      reconciler->Reconcile(descriptor.id, descriptor, compatible, capabilities_);
  if (corrected != nullptr) {
    *corrected = result.corrected || profile_corrected;
  }
  if (correction_reason_key != nullptr) {
    *correction_reason_key = profile_corrected && result.correction_reason_key.empty()
        ? "settings.graphics.for_display" : result.correction_reason_key;
  }
  return result.ok ? result.effective : descriptor.compiled_default;
}

Value Service::EffectiveValue(SettingId id) const {
  const Descriptor* descriptor = DescriptorFor(id);
  if (descriptor == nullptr) {
    return Value{};
  }
  if (const auto it = external_.find(id); it != external_.end()) {
    return it->second;
  }
  bool corrected = false;
  std::string reason;
  return ReconcileEffective(*descriptor, RequestedValue(id), &corrected, &reason);
}

void Service::SetApplicationRecord(SettingId id, const ApplicationRecord& record) {
  application_records_[id] = record;
}

Source Service::EffectiveSource(SettingId id) const {
  const Descriptor* descriptor = DescriptorFor(id);
  const bool provider_row = descriptor != nullptr && descriptor->provider == Provider::kUltimate;
  if (external_.count(id) != 0) {
    return external_source_.count(id) != 0 ? external_source_.at(id) : Source::kCommandLine;
  }
  return SourceFor(id, provider_row);
}

bool Service::IsOverridden(SettingId id) const { return external_.count(id) != 0; }

Snapshot Service::GetSnapshot() const {
  Snapshot snapshot;
  snapshot.schema_version = kSnapshotSchemaVersion;
  snapshot.revision = revision_;
  snapshot.capabilities = capabilities_;
  snapshot.descriptors = descriptors_;
  snapshot.fields.reserve(descriptors_.size());
  for (const Descriptor& descriptor : descriptors_) {
    FieldState field;
    field.id = descriptor.id;
    field.requested = RequestedValue(descriptor.id);
    if (const auto it = pending_.find(descriptor.id); it != pending_.end()) {
      field.pending = it->second;
    } else {
      field.pending = field.requested;
    }

    const bool provider_row = descriptor.provider == Provider::kUltimate;
    if (const auto it = external_.find(descriptor.id); it != external_.end()) {
      field.effective = it->second;
      field.overridden = true;
      field.effective_source = external_source_.count(descriptor.id) != 0
                                   ? external_source_.at(descriptor.id)
                                   : Source::kCommandLine;
    } else {
      field.effective =
          ReconcileEffective(descriptor, field.requested, &field.corrected,
                             &field.correction_reason_key);
      field.effective_source = SourceFor(descriptor.id, provider_row);
    }

    if (const auto origin = store_.document().origins.find(descriptor.id);
        origin != store_.document().origins.end()) {
      field.origin = origin->second;
    }
    if (const auto boot = boot_effective_.find(descriptor.id); boot != boot_effective_.end()) {
      field.restart_required = descriptor.restart_scoped() &&
          !WindowManagedOrientationPreference(descriptor.id) && !ValueEquals(field.requested, boot->second);
    }
    field.running = field.effective;
    if (const auto applied = application_records_.find(descriptor.id);
        applied != application_records_.end()) {
      const ApplicationRecord& record = applied->second;
      field.running = record.running;
      field.application_boundary = record.boundary;
      field.application_phase = record.phase;
      field.application_generation = record.generation;
      field.application_reason = record.reason;
      field.restart_required = !ValueEquals(record.saved, record.running) &&
          (record.boundary == ApplyBoundary::kProcessRestart ||
           record.phase == ApplyPhase::kFailed || record.phase == ApplyPhase::kRefused);
    }
    snapshot.fields.push_back(std::move(field));
  }
  return snapshot;
}

uint64_t Service::BeginEdit(uint64_t base_revision) {
  if (base_revision != revision_) {
    return 0;  // stale: the caller re-reads GetSnapshot() and starts again
  }
  pending_.clear();
  pending_defaults_ = false;
  pending_capability_revision_ = 0;
  txn_ = ++txn_seq_;
  return txn_;
}

CommitResult Service::SelectMobilePerformancePlus() {
  // The icon shortcut may be used while a guest settings page holds a draft.
  // Run an independent transaction and give the draft back to that page.
  const auto draft_txn = txn_;
  const auto draft_capabilities = pending_capability_revision_;
  const auto draft_defaults = pending_defaults_;
  auto draft = std::move(pending_);

  const auto txn = BeginEdit(revision_);
  const Value mode{.kind = ValueKind::kEnum, .text = "performance_plus"};
  const auto valid = Set(txn, SettingId::kMobileRenderScaleMode, mode, capability_revision_);
  auto result = valid.ok ? Commit(txn)
                         : CommitResult{.status = CommitStatus::kInvalid, .errors = {valid.reason_key}};
  pending_ = std::move(draft);
  pending_defaults_ = draft_defaults;
  pending_capability_revision_ = draft_capabilities;
  txn_ = draft_txn;
  return result;
}

ValidationResult Service::Set(uint64_t txn, SettingId id, const Value& value,
                             uint64_t capability_revision) {
  if (txn == 0 || txn != txn_) {
    return ValidationResult{false, "settings.stale_transaction"};
  }
  const Descriptor* descriptor = DescriptorFor(id);
  if (descriptor == nullptr) {
    return ValidationResult{false, "settings.unknown_row"};
  }
  if (IsAction(id)) {
    return ValidationResult{false, "settings.action_not_settable"};
  }
  if (descriptor->availability == Availability::kHidden) {
    return ValidationResult{false, "settings.row_hidden"};
  }
  if (descriptor->availability == Availability::kVisibleDisabled) {
    return ValidationResult{false, descriptor->disabled_reason_key.empty()
                                       ? std::string("settings.row_disabled")
                                       : descriptor->disabled_reason_key};
  }
  if (external_.count(id) != 0) {
    const Source source = external_source_.count(id) != 0 ? external_source_.at(id)
                                                         : Source::kCommandLine;
    return ValidationResult{false, OverrideExplanation(source, SettingIdToken(id))};
  }
  if (capability_revision != capability_revision_) {
    // The choices this edit was based on are stale; refuse rather than clamp by index.
    return ValidationResult{false, "settings.capabilities_changed"};
  }
  if (pending_capability_revision_ != 0 &&
      pending_capability_revision_ != capability_revision) {
    return ValidationResult{false, "settings.capabilities_changed"};
  }
  const Reconciler* reconciler = reconciler_ != nullptr ? reconciler_ : &default_reconciler_;
  const ValidationResult validation = reconciler->Validate(id, *descriptor, value, capabilities_);
  if (!validation.ok) {
    return validation;
  }
  pending_[id] = value;
  pending_capability_revision_ = capability_revision;
  return validation;
}

ValidationResult Service::StageRestore(uint64_t txn, RestoreProfile profile) {
  if (txn == 0 || txn != txn_) return {false, "settings.stale_transaction"};
  // Build a complete batch before changing the transaction. Provider file rows are included
  // whenever an installed compatible payload has a safe writer, even for an inactive target.
  std::map<SettingId, Value> defaults;
  for (const Descriptor& descriptor : descriptors_) {
    if (descriptor.widget == WidgetKind::kAction || external_.contains(descriptor.id)) continue;
    if (WindowManagedOrientationPreference(descriptor.id)) continue;
    if (!IsProviderFileRow(descriptor.id)) {
      if (descriptor.id == SettingId::kNotePrecision) {
        // Persist Default when restoring a different value so a legacy Ultimate
        // preference cannot take over again on a later boot.
        if (!ValueEquals(RequestedValue(descriptor.id), descriptor.compiled_default))
          defaults.emplace(descriptor.id, descriptor.compiled_default);
        continue;
      }
      if (descriptor.id == SettingId::kTarget && provider_ &&
          provider_->Readiness() == ProviderReadiness::kCompatible) {
        // A new installed profile selects Ultimate (the launcher's first-run target).
        // Clearing this key instead selects the schema's base-game fallback, which made
        // Restore defaults boot the wrong game even with a compatible payload present.
        Value first_run_target = descriptor.compiled_default;
        first_run_target.text = "ultimate";
        if (!ValueEquals(RequestedValue(descriptor.id), first_run_target))
          defaults.emplace(descriptor.id, first_run_target);
        continue;
      }
      // An omitted native key means "use the default". Clearing the saved value also works
      // when a compiled graphics default is unavailable on this device; the normal boot
      // reconciler then selects its supported effective value.
      if (store_.document().values.contains(descriptor.id))
        defaults.emplace(descriptor.id, Value{});
      continue;
    }
    if (!provider_ || provider_->Readiness() != ProviderReadiness::kCompatible) continue;
    const auto provider_default = provider_defaults_.find(descriptor.id);
    Value value = provider_default == provider_defaults_.end()
                      ? descriptor.compiled_default : provider_default->second;
    if (provider_default == provider_defaults_.end() && value.kind == ValueKind::kEnum &&
        !descriptor.choices.empty() &&
        std::none_of(descriptor.choices.begin(), descriptor.choices.end(),
                     [&](const Choice& choice) { return choice.token == value.text; })) {
      // An installed provider may add or rename its first (off/default) choice without
      // declaring a matching initialization value. Its own inventory is authoritative.
      value.text = descriptor.choices.front().token;
    }
    if (ValueEquals(RequestedValue(descriptor.id), value)) continue;
    const Reconciler* reconciler = reconciler_ ? reconciler_ : &default_reconciler_;
    const ValidationResult valid = value.kind == ValueKind::kNone
        ? ValidationResult{true, ""}
        : reconciler->Validate(descriptor.id, descriptor, value, capabilities_);
    if (!valid.ok) return valid;
    defaults.emplace(descriptor.id, value);
  }
  if (profile == RestoreProfile::kVanilla) {
    // Begin with the same release/provider defaults as Recommended, then replace only
    // the preferences that differ from the retail presentation. Never invoke an action
    // or touch ConsoleSaveData/SaveData (calibration, audio, presets, or progress).
    const auto boolean = [](bool on) { Value v; v.kind = ValueKind::kBool; v.boolean = on; return v; };
    const auto token = [](const char* text) { Value v; v.kind = ValueKind::kEnum; v.text = text; return v; };
    Value hidden;
    hidden.kind = ValueKind::kList;
    hidden.list = {"rbbz_rhythmverse"};
    // Stage a quality tier the current menu can accept. Its height maps to the
    // 16:9 equivalent when the saved aspect policy takes effect after restart.
    Value vanilla_resolution;
    vanilla_resolution.kind = ValueKind::kEnum;
    vanilla_resolution.text = ProfileResolutionChoices(ResolutionProfileDisplay()).back().token;
    const std::map<SettingId, Value> vanilla{
        {SettingId::kTarget, token("common")},
        {SettingId::kStartup, token("normal")},
        {SettingId::kLoadGuard, token("off")},
        {SettingId::kDlcMenuSongs, boolean(false)},
        {SettingId::kPlayCurrentSong, boolean(false)},
        {SettingId::kRefreshMusicLibrary, boolean(false)},
        {SettingId::kHideAchievements, boolean(false)},
        {SettingId::kUnlockAll, boolean(false)},
        {SettingId::kDisplay, token("fullscreen")},
        {SettingId::kOrientation, token("landscape")},
        {SettingId::kInterfaceOrientation, token("landscape")},
        {SettingId::kGameplayOrientation, token("landscape")},
        {SettingId::kAspectRatio, token("16:9")},
        {SettingId::kForce16By9, boolean(true)},
        {SettingId::kRenderScale, token("1x")},
        {SettingId::kInterfaceResolution, vanilla_resolution},
        {SettingId::kGameplayResolution, vanilla_resolution},
        {SettingId::kVsync, boolean(true)},
        {SettingId::kAntiAliasing, token("native")},
        {SettingId::kFiltering, token("native")},
        {SettingId::kHideOfflinePrompts, boolean(false)},
        {SettingId::kHideMainMenu, boolean(true)},
        {SettingId::kHiddenMainMenu, hidden},
        {SettingId::kHideDownloadContent, boolean(false)},
        {SettingId::kHideExitGame, boolean(false)},
        {SettingId::kQuickRestart, boolean(false)},
        {SettingId::kShowRunComparison, boolean(true)},
        {SettingId::kRhythmVerse, boolean(false)},
        {SettingId::kMusicPlayer, boolean(false)},
        {SettingId::kBackgroundMusicNavigation, boolean(false)},
        {SettingId::kShowMessages, boolean(false)},
        {SettingId::kShowRecommendations, boolean(false)},
        {SettingId::kShowCurrency, boolean(true)},
        {SettingId::kSettingsLabels, boolean(false)},
        {SettingId::kButtonScheme, token("retail")},
        {SettingId::kButtonLayoutMode, token("manual")},
    };
    const Reconciler* reconciler = reconciler_ ? reconciler_ : &default_reconciler_;
    for (const auto& [id, value] : vanilla) {
      const Descriptor* descriptor = DescriptorFor(id);
      if (!descriptor || external_.contains(id)) continue;
      const bool provider = IsProviderFileRow(id);
      if (provider && (!provider_ || provider_->Readiness() != ProviderReadiness::kCompatible)) continue;
      // Platform-fixed controls stay at the release default (e.g. device aspect on iOS).
      // Hidden legacy preferences were already removed by the default batch above.
      if (!provider && descriptor->availability != Availability::kVisible) continue;
      const ValidationResult valid = reconciler->Validate(id, *descriptor, value, capabilities_);
      if (!valid.ok) {
        // A backend may not support retail AA/filtering. Falling back to its recommended
        // default is closer than retaining a previous custom setting or refusing the profile.
        if (id == SettingId::kAntiAliasing || id == SettingId::kFiltering ||
            id == SettingId::kInterfaceResolution || id == SettingId::kGameplayResolution) continue;
        return valid;
      }
      if (!ValueEquals(RequestedValue(id), value)) defaults[id] = value;
      else defaults.erase(id);  // replace a pending default deletion with this explicit value
    }
  }
  pending_ = std::move(defaults);
  pending_defaults_ = true;
  pending_capability_revision_ = capability_revision_;
  return {true, ""};
}

Value Service::CancelField(uint64_t txn, SettingId id) {
  if (txn == 0 || txn != txn_) {
    return Value{};
  }
  const Value previous = RequestedValue(id);
  pending_.erase(id);
  if (pending_.empty()) pending_capability_revision_ = 0;
  return previous;
}

std::filesystem::path Service::JournalPath() const {
  std::filesystem::path journal = store_.paths().settings_file;
  if (!journal.empty()) {
    journal += ".commit-journal";
  }
  return journal;
}

CommitResult Service::Commit(uint64_t txn) {
  CommitResult result;
  result.saved_revision = revision_;
  last_commit_changes_.clear();
  if (txn == 0 || txn != txn_) {
    result.status = CommitStatus::kInvalid;
    result.errors.push_back("settings.stale_transaction");
    return result;
  }
  if (pending_.empty()) {
    result.status = CommitStatus::kNoChanges;
    pending_defaults_ = false;
    pending_capability_revision_ = 0;
    txn_ = 0;
    return result;
  }
  if (pending_capability_revision_ != capability_revision_) {
    result.status = CommitStatus::kInvalid;
    result.errors.push_back("settings.capabilities_changed");
    return result;
  }
  const Reconciler* reconciler = reconciler_ != nullptr ? reconciler_ : &default_reconciler_;
  for (const auto& [id, value] : pending_) {
    const Descriptor* descriptor = DescriptorFor(id);
    const bool provider_restore = pending_defaults_ && IsProviderFileRow(id) && provider_ &&
                                  provider_->Readiness() == ProviderReadiness::kCompatible;
    const bool native_restore = pending_defaults_ && !IsProviderFileRow(id) &&
                                value.kind == ValueKind::kNone;
    if (descriptor == nullptr ||
        ((descriptor->availability == Availability::kHidden ||
          descriptor->availability == Availability::kVisibleDisabled) &&
         !provider_restore && !native_restore) ||
        external_.count(id) != 0) {
      result.status = CommitStatus::kInvalid;
      result.errors.push_back("settings.row_unavailable");
      return result;
    }
    const ValidationResult validation = native_restore ||
                                        (value.kind == ValueKind::kNone &&
                                         descriptor->compiled_default.kind == ValueKind::kNone)
        ? ValidationResult{true, ""}
        : reconciler->Validate(id, *descriptor, value, capabilities_);
    if (!validation.ok) {
      result.status = CommitStatus::kInvalid;
      result.errors.push_back(validation.reason_key);
      return result;
    }
  }

  rb_blitz::fs::FileLock commit_lock;
  std::string error;
  const auto previous_revision = revision_;
  if (!commit_lock.Acquire(JournalPath(), &error)) {
    result.status = CommitStatus::kIoError;
    result.errors.push_back(error);
    return result;
  }
  std::string recovery_reason;
  if (!RecoverCommit(&recovery_reason) && !ParkJournal(recovery_reason)) {
    // Either the interrupted save could be finished, or it is out of the way. Anything else means
    // the journal really cannot be touched, which is an I/O failure of this commit.
    result.status = CommitStatus::kIoError;
    result.errors.push_back(recovery_error_);
    return result;
  }

  std::map<SettingId, Value> provider_rows;
  std::map<SettingId, Value> native_rows;
  bool restart = revision_ != previous_revision;
  for (const auto& [id, value] : pending_) {
    if (ValueEquals(RequestedValue(id), value)) continue;
    if (IsProviderFileRow(id)) {
      provider_rows[id] = value;
    } else {
      native_rows[id] = value;
    }
    const Descriptor* descriptor = DescriptorFor(id);
    if (descriptor != nullptr && descriptor->restart_scoped()) {
      restart = true;
    }
  }
  // P9: remember what this commit touched before `pending_` is cleared, so the caller can ask
  // the application-strategy seam what applies live and what waits for a restart.
  const bool native = !native_rows.empty();
  const bool combined = native && !provider_rows.empty();
  const std::filesystem::path journal = JournalPath();
  if (!provider_rows.empty() &&
      (!provider_ || provider_->Readiness() != ProviderReadiness::kCompatible)) {
    result.status = CommitStatus::kPartial;
    result.errors.push_back("settings.provider_unavailable");
    return result;
  }
  if (combined && !journal.empty()) {
    toml::Document recovery;
    recovery.Set("", "schema_version", "1");
    for (const auto& [id, value] : native_rows) {
      JournalSet(recovery, "native", id, value);
      const auto previous = store_.document().values.find(id);
      if (previous != store_.document().values.end()) JournalSet(recovery, "base", id, previous->second);
    }
    for (const auto& [id, value] : provider_rows) JournalSet(recovery, "provider", id, value);
    if (!WriteFileAtomic(journal, recovery.Render(), &error)) {
      result.status = CommitStatus::kIoError;
      result.errors.push_back(error);
      return result;
    }
  }

  bool wrote_native = false;
  bool provider_written = revision_ != previous_revision;
  if (native) {
    for (const auto& [id, value] : native_rows) store_.MarkChanged(id, value, Origin::kManual);
    const SaveOutcome outcome = store_.Save();
    switch (outcome.status) {
      case CommitStatus::kConflict:
        result.status = CommitStatus::kConflict;
        result.conflicts = outcome.conflicts;
        result.errors = outcome.errors;
        break;
      case CommitStatus::kInvalid:
      case CommitStatus::kIoError:
        result.status = outcome.status;
        result.errors = outcome.errors;
        break;
      default:
        wrote_native = outcome.wrote;
        break;
    }
    if (result.status == CommitStatus::kConflict || result.status == CommitStatus::kInvalid ||
        result.status == CommitStatus::kIoError) {
      if (!journal.empty()) {
        std::error_code ignored;
        std::filesystem::remove(journal, ignored);
      }
      store_.Load();  // Restore requested state; pending edits remain available for retry.
      return result;
    }
  }

  if (!provider_rows.empty()) {
    if (provider_ == nullptr) {
      result.status = CommitStatus::kPartial;
      result.errors.push_back("settings.provider_unavailable");
    } else {
      const ProviderSaveResult saved = provider_->Save(provider_rows);
      provider_written = saved.durable;
      if (!saved.durable) {
        result.status = CommitStatus::kPartial;
        if (!saved.error.empty()) {
          result.errors.push_back(saved.error);
        }
      } else {
        for (const auto& [id, value] : provider_rows) provider_values_[id] = value;
      }
    }
  }

  if (result.status != CommitStatus::kPartial && (wrote_native || provider_written) &&
      revision_ == previous_revision) {
    ++revision_;  // only a durable commit advances the revision
  }
  if (result.status != CommitStatus::kPartial) {
    result.status = (wrote_native || provider_written) ? CommitStatus::kSaved : CommitStatus::kNoChanges;
    if (!journal.empty()) {
      std::error_code ignored;
      std::filesystem::remove(journal, ignored);
    }
    for (const auto& [id, value] : pending_) boot_corrections_.erase(id);
  }

  result.saved_revision = revision_;
  result.restart_required = result.status != CommitStatus::kPartial && restart && (wrote_native || provider_written);
  result.provider_written = provider_written;
  // Report only values whose own persistence succeeded. A partial provider failure can follow a
  // durable native write; the runtime applier must never consume the unsaved provider half.
  if (wrote_native) last_commit_changes_.insert(native_rows.begin(), native_rows.end());
  if (provider_written && result.status != CommitStatus::kPartial)
    last_commit_changes_.insert(provider_rows.begin(), provider_rows.end());
  if (result.status != CommitStatus::kPartial) {
    pending_.clear();
    pending_defaults_ = false;
    pending_capability_revision_ = 0;
    txn_ = 0;
  }
  return result;
}

// An interrupted save that this process cannot finish is **set aside**, not left in place.
//
// Recovery runs inside every commit, before anything is written (a crash between settings.toml and
// the provider's file is what the journal exists for), so a journal nobody can complete refuses
// *every* future save for the life of the installation. Measured on an installed copy 2026-10-14: a
// journal whose provider rows the encoder could no longer spell made each edit answer "io error"
// with that row's name, and the menu told the player the settings folder might not be writable. The
// bytes are kept (`<file>.stale`, numbered when that name is taken) so the state stays inspectable;
// what changes is that the player can save again.
bool Service::ParkJournal(const std::string& reason) {
  const std::filesystem::path journal = JournalPath();
  if (journal.empty()) {
    return true;
  }
  std::error_code ec;
  std::filesystem::path target = journal;
  target += ".stale";
  for (int suffix = 1; suffix < 100 && std::filesystem::exists(target, ec); ++suffix) {
    target = journal;
    target += ".stale" + std::to_string(suffix);
  }
  std::filesystem::rename(journal, target, ec);
  if (ec) {
    recovery_error_ = "cannot set aside the interrupted save " + journal.string() + ": " +
                      ec.message();
    return false;
  }
  // The note names the file rather than the whole path: a response message is bounded (256 bytes,
  // `BoundMessage` in src/hooks/settings_bridge.cpp) because it is for a person reading a log, and a
  // settings directory can easily be longer than the reason put beside it. The boot already logs the
  // directory the writes land in.
  recovery_error_ = "the interrupted save was kept as " + target.filename().string() + " (" +
                    (reason.empty() ? "no reason reported" : reason) + ")";
  return true;
}

bool Service::RecoverCommit(std::string* error) {
  std::string text;
  bool exists = false;
  if (!ReadFileText(JournalPath(), &text, &exists)) {
    *error = "Cannot read settings commit journal";
    return false;
  }
  if (!exists) { recovery_error_.clear(); return true; }
  bool parsed = false;
  const auto journal = toml::Document::Parse(text, &parsed, error);
  std::map<SettingId, Value> native, base, provider;
  if (!parsed || journal.Get("", "schema_version").value != "1" ||
      !JournalRead(journal, "native", descriptors_, &native) ||
      !JournalRead(journal, "base", descriptors_, &base) ||
      !JournalRead(journal, "provider", descriptors_, &provider) || provider.empty() || native.empty()) {
    *error = "Unrecognized settings commit journal; original files retained";
    return false;
  }
  const auto disk = LoadSettingsDocument(paths_.settings_file);
  if (!disk.usable()) { *error = disk.error; return false; }
  bool committed = true, unchanged = true;
  for (const auto& [id, value] : native) {
    if (IsProviderFileRow(id)) { *error = "Invalid native journal row"; return false; }
    const auto current = disk.document.values.find(id);
    const auto previous = base.find(id);
    committed &= value.kind == ValueKind::kNone ? current == disk.document.values.end()
        : current != disk.document.values.end() && ValueEquals(current->second, value);
    unchanged &= previous == base.end() ? current == disk.document.values.end()
        : current != disk.document.values.end() && ValueEquals(current->second, previous->second);
  }
  if (!committed && !unchanged) {
    *error = "Settings changed since the interrupted save; recovery journal retained";
    return false;
  }
  if (committed) {
    if (!provider_ || provider_->Readiness() != ProviderReadiness::kCompatible) {
      *error = "Settings recovery needs the compatible Ultimate provider";
      return false;
    }
    for (const auto& [id, value] : provider) {
      const auto* descriptor = DescriptorFor(id);
      if (!IsProviderFileRow(id) || !descriptor ||
          !default_reconciler_.Validate(id, *descriptor, value, capabilities_).ok) {
        *error = "Interrupted provider settings are incompatible with this installation";
        return false;
      }
    }
    const auto saved = provider_->Save(provider);
    if (!saved.durable) { *error = saved.error; return false; }
    for (const auto& [id, value] : provider) provider_values_[id] = value;
    store_.Load();
    ++revision_;
  }
  std::error_code ec;
  std::filesystem::remove(JournalPath(), ec);
  if (ec) { *error = "Cannot finish settings recovery: " + ec.message(); return false; }
  recovery_error_.clear();
  return true;
}

void Service::Cancel(uint64_t txn) {
  if (txn == txn_) {
    pending_.clear();
    pending_defaults_ = false;
    txn_ = 0;
  }
}

ActionResult Service::Invoke(SettingId action, uint64_t request_id) {
  if (action == SettingId::kUnhideAllSongs) {
    if (!unhide_songs_) return {false, "settings.song_management_unavailable"};
    return unhide_songs_();
  }
  if (action != SettingId::kUnlockOnlineAchievements) {
    return ActionResult{false, "settings.unknown_action"};
  }
  if (provider_ == nullptr) {
    return ActionResult{false, "settings.provider_unavailable"};
  }
  return provider_->Invoke(action, request_id);
}

RestartResult Service::RequestRestart(uint64_t saved_revision, uint64_t request_id) {
  RestartResult result;
  std::error_code ec;
  if (std::filesystem::exists(JournalPath(), ec) || ec) {
    result.status = RestartStatus::kNotSaved;
    result.error = "settings.partial_save";
    return result;
  }
  if (saved_revision != revision_) {
    result.status = RestartStatus::kStaleRevision;
    result.error = "settings.stale_revision";
    return result;
  }
  if (restart_requested_) {
    result.status = RestartStatus::kAlreadyRequested;
    return result;
  }
  restart_requested_ = true;
  restart_request_id_ = request_id;
  result.status = RestartStatus::kOk;
  return result;
}

}  // namespace rb_blitz::settings
