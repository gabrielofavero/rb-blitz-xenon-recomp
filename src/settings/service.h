// SPDX-License-Identifier: GPL-2.0-only
// rb_blitz - ReXGlue Recompiled Project
//
// P3 — the settings service (contracts §5.2/§5.3/§5.7/§5.8/§6). It owns requested/effective/
// pending state, revisioned edit transactions, the durable commit, the provider save seam and
// the restart handshake. Capability reconciliation stays behind the pure Reconciler interface
// P4 implements; the provider save stays behind ProviderSink, which P6 implements, and P3
// never reports a provider save as durable on its own word.
//
// SDK-free: the service is host logic and the tests drive it with no boot.

#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "profile/profile.h"
#include "settings/model.h"
#include "settings/hot_apply.h"
#include "settings/migration.h"
#include "settings/paths.h"
#include "settings/schema.h"
#include "settings/store.h"

namespace rb_blitz::settings {

// §5.7: whether the installed provider can be used at all, independent of the active target.
enum class ProviderReadiness : uint8_t {
  kAbsent,
  kInactiveTarget,
  kCompatible,
  kUnrecognizedShape,
};

struct ProviderSaveResult {
  bool durable = false;  // host I/O completion confirmed against the real file
  std::string error;
};

// The provider integration seam (P6). P3 holds a pointer and reports exactly what the sink
// reports — no sink means a commit that touches a provider row is a partial save, never a
// fake success.
class ProviderSink {
 public:
  virtual ~ProviderSink() = default;
  virtual ProviderReadiness Readiness() const = 0;
  // The provider's current values for its own rows (read from the installed payload).
  virtual std::map<SettingId, Value> ReadValues() const { return {}; }
  // Persist the provider rows named in `pending`. Durable only against the real file.
  virtual ProviderSaveResult Save(const std::map<SettingId, Value>& pending) = 0;
  // One immediate action (e.g. the achievements grant) with a one-shot request id.
  virtual ActionResult Invoke(SettingId action, uint64_t request_id) = 0;
};

struct Reconciliation {
  bool ok = true;
  std::string reason_key;
  Value effective;
  bool corrected = false;
  std::string correction_reason_key;
};

// P0's pure reconciliation interface. P4 replaces this with the real graphics policy; the
// default implementation only enforces the row's own kind and choice set and passes a valid
// value through unchanged.
class Reconciler {
 public:
  virtual ~Reconciler() = default;
  virtual ValidationResult Validate(SettingId id, const Descriptor& descriptor, const Value& value,
                                    const CapabilitySnapshot& caps) const;
  virtual Reconciliation Reconcile(SettingId id, const Descriptor& descriptor,
                                   const Value& requested, const CapabilitySnapshot& caps) const;
};

// §5.8. Every method runs on the caller's thread; no guest pointer crosses it.
class Service {
 public:
  explicit Service(StorePaths paths,
                   schema::ReleaseSettings release = schema::CurrentReleaseSettings());
  ~Service();

  // --- boot ---------------------------------------------------------------
  // Loads settings.toml, migrates a legacy profile when one is supplied, and resolves the
  // document into requested/effective state. `legacy` may be null when there is none;
  // `legacy_usable` false reports an unreadable legacy file without importing from it.
  DocumentStatus Boot(const rb_blitz::profile::Profile* legacy, const PathEntry& existing_paths,
                      MigrationResult* migration, bool legacy_usable = true);

  // The host installs the probed capabilities (P2/P4) and the provider (P6).
  void SetCapabilities(CapabilitySnapshot capabilities);
  const CapabilitySnapshot& capabilities() const { return capabilities_; }
  // The settings owner installs valid drawable sizes supplied by the window publisher.
  void SetMobileDrawableSize(DisplayMode size);
  bool MobileWindowPortrait() const;
  // Desktop resolution choices use the aspect selected for the active render profiles.
  DisplayMode ResolutionProfileDisplay(std::optional<bool> force_16_by_9 = {}) const;
  bool UsesForcedResolutionAspect() const { return force_16_by_9_; }
  void SetResolutionProfileAspect(bool force_16_by_9);
  DisplayMode RenderScalePixels(SettingId id, int value) const;
  void SetReconciler(const Reconciler* reconciler);
  void SetProviderSink(ProviderSink* sink);
  bool has_provider_sink() const { return provider_ != nullptr; }
  void SetProviderChoices(std::map<SettingId, std::vector<Choice>> choices);
  void SetProviderValues(std::map<SettingId, Value> values);
  void SetProviderDefaults(std::map<SettingId, Value> values);
  // Seed the optional mobile HUD once, after a fresh profile's provider is ready.
  CommitResult ApplyFirstBootMobileHudDefaults();
  // Values an explicit developer config / environment / CLI won, with the source that won.
  void SetOverrides(std::map<SettingId, Value> values, std::map<SettingId, Source> sources);
  void SetBootValues(std::map<SettingId, Value> values, std::string reason);
  void SetMenuRows(std::vector<Choice> rows);  // P10's Hide Main Menu seam
  void RefreshControllerSchemes();  // boot scan changed schema's native catalog

  Store& store() { return store_; }
  const Store& store() const { return store_; }
  DocumentStatus load_status() const { return load_status_; }
  uint64_t revision() const { return revision_; }
  uint64_t capability_revision() const { return capability_revision_; }
  // What happened to an interrupted save: empty when there was none to finish, and otherwise the
  // reason a *completed* one could not be finished - the callers log it, because a journal that is
  // set aside is a data point the player's install cannot otherwise report.
  const std::string& recovery_error() const { return recovery_error_; }
  // The same note, reported **once**: whoever logs it takes it away, so one parked journal does not
  // decorate every later commit. A park that happens during a commit is only ever visible here, and
  // a silent one would look exactly like a commit that had nothing to say.
  std::string TakeRecoveryNote();

  // --- the frozen bridge API ---------------------------------------------
  Snapshot GetSnapshot() const;
  uint64_t BeginEdit(uint64_t base_revision);
  CommitResult SelectMobilePerformancePlus();
  ValidationResult Set(uint64_t txn, SettingId id, const Value& value,
                       uint64_t capability_revision);
  enum class RestoreProfile { kRecommended, kVanilla };
  // Presets affect project settings only; native console/player saves are untouched.
  ValidationResult StageRestore(uint64_t txn, RestoreProfile profile);
  ValidationResult StageDefaults(uint64_t txn) {
    return StageRestore(txn, RestoreProfile::kRecommended);
  }
  Value CancelField(uint64_t txn, SettingId id);
  CommitResult Commit(uint64_t txn);
  void Cancel(uint64_t txn);
  ActionResult Invoke(SettingId action, uint64_t request_id);
  void SetSongVisibilityActions(std::function<size_t()> count, std::function<ActionResult()> unhide) {
    hidden_song_count_ = std::move(count);
    unhide_songs_ = std::move(unhide);
  }
  size_t HiddenSongCount() const { return hidden_song_count_ ? hidden_song_count_() : 0; }
  RestartResult RequestRestart(uint64_t saved_revision, uint64_t request_id);

  // --- helpers the UI and the boot wiring read ---------------------------
  const Descriptor* DescriptorFor(SettingId id) const;
  Value RequestedValue(SettingId id) const;
  // The provider file's last durably loaded or saved value, excluding staged edits and
  // settings.toml or command-line overrides. Runtime guest assignment must read this source.
  const Value* CommittedProviderValue(SettingId id) const;
  Value EffectiveValue(SettingId id) const;
  Source EffectiveSource(SettingId id) const;
  bool IsOverridden(SettingId id) const;
  const std::vector<Descriptor>& descriptors() const { return descriptors_; }
  // P9: the rows the **last** Commit wrote, so the boot wiring can hand them to the
  // application-strategy seam (settings/hot_apply.h) - the hot ones go live, the rest wait for
  // the restart prompt. Empty before the first commit, and cleared by a commit with nothing to
  // write. Commit clears its own `pending_`, so this is the only way to ask afterwards.
  const std::map<SettingId, Value>& last_commit_changes() const { return last_commit_changes_; }
  // The boot owns runtime execution; it publishes acknowledged application state here so a
  // snapshot never has to infer a live effect from a successful file save.
  void SetApplicationRecord(SettingId id, const ApplicationRecord& record);

 private:
  void RefreshDescriptors();
  bool WindowManagedOrientationPreference(SettingId id) const;
  Value ReconcileEffective(const Descriptor& descriptor, const Value& requested, bool* corrected,
                           std::string* correction_reason_key) const;
  Source SourceFor(SettingId id, bool provider_row) const;
  std::filesystem::path JournalPath() const;
  bool RecoverCommit(std::string* error);
  // Moves an interrupted save's journal aside so it cannot refuse the next one (see service.cpp).
  bool ParkJournal(const std::string& reason);

  StorePaths paths_;
  schema::ReleaseSettings release_;
  Store store_;
  CapabilitySnapshot capabilities_;
  std::vector<Descriptor> descriptors_;
  std::map<SettingId, Value> provider_values_;
  std::map<SettingId, Value> provider_defaults_;
  std::map<SettingId, std::vector<Choice>> provider_choices_;
  std::string recovery_error_;
  std::map<SettingId, Value> external_;
  std::map<SettingId, Source> external_source_;
  std::map<SettingId, Value> boot_effective_;
  std::map<SettingId, Value> boot_corrections_;
  std::map<SettingId, std::string> boot_correction_reasons_;
  DocumentStatus load_status_ = DocumentStatus::kMissing;
  Reconciler default_reconciler_;
  const Reconciler* reconciler_ = nullptr;
  ProviderSink* provider_ = nullptr;
  std::function<size_t()> hidden_song_count_;
  std::function<ActionResult()> unhide_songs_;
  bool capabilities_set_ = false;
  bool force_16_by_9_ = false;
  bool mobile_hud_defaults_applied_ = false;
  uint64_t revision_ = 0;
  uint64_t capability_revision_ = 1;
  uint64_t txn_seq_ = 0;
  uint64_t txn_ = 0;
  uint64_t pending_capability_revision_ = 0;
  std::map<SettingId, Value> pending_;
  bool pending_defaults_ = false;
  std::map<SettingId, Value> last_commit_changes_;
  std::map<SettingId, ApplicationRecord> application_records_;
  bool restart_requested_ = false;
  uint64_t restart_request_id_ = 0;
};

// Nil-order helper: the rows whose value lives in the provider's own file rather than
// settings.toml. kUnlockAll is the exception — it persists under [ultimate_overrides].
bool IsProviderFileRow(SettingId id);

}  // namespace rb_blitz::settings
