// SPDX-License-Identifier: GPL-2.0-only
// rb_blitz - ReXGlue Recompiled Project
//
// P11a — the guest channel's real store: P3's `Service` behind P1's `RequestSink`.
//
// P1 built the transport with an in-memory stand-in (`MemorySink`) because P3's store did not exist
// yet, and P9's live-apply note (docs/settings/architecture.md (part 6, hot apply and restart) §6.3) named the
// step this file performs: "when the coordinator wires the real service, the same three calls move
// onto Service::last_commit_changes() (P9 added it) and the seam is unchanged". So this is not a
// second channel - it is the same frames, the same ops and the same one-bit answers, with the menu
// now editing `settings.toml` through the service's transactions instead of a map in the process.
//
// SDK-free on purpose, and that is the point: the sink can be driven by a real `Service` over a
// temporary directory with no emulator, no window and no boot, so tests/settings_bridge_service_tests.cpp
// proves a full edit -> set -> commit -> read-back -> restart cycle (and the ack, and the no-op rule)
// against actual bytes on disk.
//
// ---------------------------------------------------------------------------------------------
// Which rows go where, and why the split is not an accident
// ---------------------------------------------------------------------------------------------
//
// Two kinds of row reach the channel, and they have different owners:
//
//   * **native rows** (target, DLC, graphics, interface, `unlock_all`) are *our* preferences and
//     they live in `settings.toml`. They go to the `Service`: a transaction, per-row validation
//     against the live capability snapshot, a durable commit, `[provenance]`, and the journal.
//   * **the provider's own rows** (`gameplay.*`, the HUD set, `letterbox`, plots/skyboxes/gems) are
//     the installed Ultimate payload's values, and its own file is their only source of truth
//     (P6). The service models them (`IsProviderFileRow`) but persisting them is the provider's
//     writer, which the channel already does after a commit (`PersistProviderRows` in
//     src/hooks/settings_bridge_hooks.cpp). So the sink keeps their values in its own small space
//     and the existing write-through stays exactly as P6 measured it - seeding included, which must
//     not look like a change and must not rewrite the player's provider file on every boot.
//   * **tokens with no row at all** (`provider.active`, the merged root's gate that P5b reads to
//     decide whether it draws the Gameplay row) are also kept locally. They are a *view* onto
//     something else's state, not a preference, and the service stores preferences.
//
// That is why `IsLocalToken` is a classification rather than a fallback: a token that is not a row
// of ours, or is a row the provider owns, is answered from the local space; everything else is the
// service's.

#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "hooks/settings_bridge.h"
#include "settings/input_bindings.h"
#include "settings/model.h"
#include "settings/dependencies.h"
#include "settings/service.h"

namespace rb_blitz::settings {

// --- wire <-> model -------------------------------------------------------
//
// The bridge carries `WireValue` and the store carries `Value`; these two functions are the only
// place the two vocabularies meet, so a wrong kind is refused once rather than coerced in three
// call sites. `descriptor` is the arbiter of the kind, exactly as `Service::Set` validates it.
bool WireFromModelValue(const Value& value, bridge::WireValue* out);
bool ModelValueFromWire(const Descriptor& descriptor, const bridge::WireValue& wire, Value* out);

// Kind-and-content equality, so a probe compares like with like (a text token is never equal to an
// integer that happens to share its digits).
bool WireValuesEqual(const bridge::WireValue& lhs, const bridge::WireValue& rhs);

// --- the sink -------------------------------------------------------------

// The one token that is not a row of ours: P5b's provider gate, which the merged root asks before it
// draws any provider row (`rbbz-settings/snapshot/provider.active/b:1`). It is a *view* onto the
// adapter's readiness, not a preference, so it lives in the sink's local space. Any *other* token
// this build does not describe is refused rather than silently accepted: a stale screen must not be
// able to stage a change that lands nowhere.
inline constexpr std::string_view kProviderGateToken = "provider.active";

class ServiceSink final : public bridge::RequestSink, public bridge::SinkQueries {
 public:
  // `service` is borrowed and must outlive this sink.
  explicit ServiceSink(Service* service) : service_(service) {}

  bridge::Response Handle(const bridge::Request& request) override;
  bool Matches(const bridge::Request& request) const override;
  bool Acknowledged(uint64_t request_id) const override;
  bool Get(std::string_view setting, bridge::WireValue* out) const override;
  const std::vector<std::string>& last_commit_changes() const override {
    return last_commit_changes_;
  }

  // The local space: a token with no row of ours, or a row the installed provider owns. Called by
  // the boot's seeding path (through the channel, so it is the same code the menu exercises).
  void SeedLocal(std::string token, bridge::WireValue value);
  // Runtime filtering can differ from an absent/legacy stored selection. Start the visibility
  // editor from what this boot actually built, then retire each baseline after its first save.
  void SeedMenuVisibility(std::vector<std::string> hidden, bool refresh_visible);
  bool GetLocal(std::string_view token, bridge::WireValue* out) const;
  // Runtime guest commands must never see an uncommitted provider edit. The ordinary Get/GetLocal
  // intentionally show staged values to the settings screen; this accessor reads only the
  // provider value last seeded from disk or durably saved by a successful commit.
  bool GetSavedLocal(std::string_view token, bridge::WireValue* out) const;

  // --- what the boot asks after a commit ----------------------------------
  // The guest's own restart request (`rbbz-settings/restart/-/-`), for P9's coordinator. The sink
  // records it; starting the child is the boot's job, because that is where the process identity
  // and the launch context live (§8).
  bool restart_requested() const { return restart_requested_; }
  bool restart_accepted() const { return restart_requested_ && restart_ok_; }
  uint64_t restart_request_id() const { return restart_request_id_; }
  // The last commit's outcome, in the terms the restart handshake needs: a durable revision, and
  // whether any `restart`-strategy row really changed.
  bool last_commit_durable() const { return last_commit_durable_; }
  uint64_t saved_revision() const { return saved_revision_; }
  bool last_commit_requires_restart() const { return last_commit_requires_restart_; }
  bool last_commit_restored_defaults() const { return last_commit_restored_defaults_; }
  void RequireRestartAfterApply() { last_commit_requires_restart_ = true; }
  // The merged root's restart prompt (owner decision, 2026-10-13): true once this session has
  // committed a change that needs a restart, and it stays true - the prompt is asked when the
  // player leaves Help & Options, not when the value changes.
  //
  // When the boot installs a query (`SetRestartPendingQuery`), that is the answer instead: it asks
  // the sharper question - does what the player saved still differ from what this process runs - so
  // a value changed and changed back does not prompt, and a hot row whose live write failed does.
  bool restart_pending() const {
    return restore_restart_pending_ ||
           (restart_pending_query_ ? restart_pending_query_() : restart_pending_);
  }
  // "kSaved" / "kNoChanges" / ... for the log line.
  std::string_view last_commit_status() const { return CommitStatusToken(last_commit_status_); }

  // Why the last commit failed, in the terms the merged screen can act on: the save-error panel
  // asks `snapshot/commit.failed/t:<token>` per reason and picks its message from the answer, so a
  // failure that is not a write failure of settings.toml no longer wears its text. Any commit that
  // succeeds (or that had nothing to do) clears it, so the panel can never explain this save with
  // an older failure.
  //
  // `kProvider` is the one case where part of the save *did* land: the settings file is written and
  // the provider's own file (or its half of an interrupted one) is not, which the screen says
  // rather than claiming nothing was saved.
  enum class CommitFailure { kNone = 0, kNotWritable, kProvider, kConflict, kOther };
  CommitFailure last_commit_failure() const { return last_commit_failure_; }
  static const char* CommitFailureToken(CommitFailure failure);

  size_t local_count() const { return local_.size(); }
  size_t handled_count() const { return handled_.size(); }

  void Reset();
  using ProviderSaver = std::function<bool(const std::map<std::string, bridge::WireValue>&,
                                           std::string*)>;
  void SetProviderSaver(ProviderSaver saver) { provider_saver_ = std::move(saver); }
  using RestartHandler = std::function<bool(uint64_t, uint64_t, uint64_t,
                                            const std::string&, std::string*)>;
  void SetRestartHandler(RestartHandler handler) { restart_handler_ = std::move(handler); }
  // The boot's value-based answer for `restart.pending` (see `restart_pending()`). Installed once,
  // after the boot has its baseline; without it the sticky bit above is the fallback, which is what
  // the sink-only tests exercise.
  using RestartPendingQuery = std::function<bool()>;
  void SetRestartPendingQuery(RestartPendingQuery query) {
    restart_pending_query_ = std::move(query);
  }
  using RenderScaleRiskQuery = std::function<bool(SettingId, const Value&)>;
  void SetRenderScaleRiskQuery(RenderScaleRiskQuery query) {
    render_scale_risk_query_ = std::move(query);
  }

  // The app owns the window, presenter and preview lifetime. The sink owns the
  // validated durable edit; Keep invokes persist only after the app has proved
  // that the requested mode presented after the switch.
  struct DisplayPreviewHooks {
    std::function<bool(std::string_view, std::string*)> begin;
    std::function<bool(const std::function<bool(std::string*)>&, std::string*)> keep;
    std::function<bool(std::string*)> revert;
    std::function<bool()> active;
    std::function<void(const Value&, uint64_t)> applied;
  };
  void SetDisplayPreviewHooks(DisplayPreviewHooks hooks) {
    display_preview_hooks_ = std::move(hooks);
  }

  // P7: the controller profile's binding rows. Null in a build without the store (the bridge
  // tests); an `input.*` token is then refused by name rather than staged into nothing.
  void SetInputBindingStore(InputBindingStore* store) { input_store_ = store; }

 private:
  RenderScaleRiskQuery render_scale_risk_query_;
  // True when the token's value is kept here rather than in the service (see the file header).
  bool IsLocalToken(std::string_view token) const;
  // The value a row currently shows: what this session staged for it, else the service's effective
  // value (§7.3: the effective value is what the row reports, with a correction explained in the
  // log, because that is what the game is actually running).
  Value CurrentValue(SettingId id) const;
  // Starts a transaction when there is none, so the guest's text form (which has no `begin` step
  // it must remember) still edits through a real transaction.
  bool EnsureTransaction(bridge::Response* response);

  Service* service_ = nullptr;
  std::map<std::string, bridge::WireValue> local_;
  std::map<std::string, bridge::WireValue> staged_local_;
  std::map<SettingId, Value> staged_;
  std::map<SettingId, Value> menu_baseline_;
  std::optional<dependencies::Plan> linked_plan_;
  std::optional<bool> pending_face_inversion_;
  uint64_t linked_revision_ = 0, linked_capability_revision_ = 0;
  // What each staged row held before this session touched it: the commit uses it to tell a real
  // change from a value written back unchanged (P9's no-op rule).
  std::map<SettingId, Value> staged_base_;
  // The token spelling the guest used for each staged row, so the reported change names the row the
  // way the screen's own table does.
  std::map<SettingId, std::string> staged_token_;
  std::map<uint64_t, bridge::Status> handled_;
  std::vector<std::string> last_commit_changes_;
  uint64_t txn_ = 0;
  bool restart_requested_ = false;
  uint64_t restart_request_id_ = 0;
  bool last_commit_durable_ = false;
  uint64_t saved_revision_ = 0;
  bool last_commit_requires_restart_ = false;
  std::string restore_profile_;  // guards retries against switching profiles mid-transaction
  bool restore_defaults_staged_ = false;
  bool last_commit_restored_defaults_ = false;
  // True while an `input.*` row is staged in the input store. A commit persists that store
  // alongside the settings transaction; its own failure is reported as a save failure.
  bool input_staged_ = false;
  InputBindingStore* input_store_ = nullptr;
  bool restart_pending_ = false;
  bool restore_restart_pending_ = false;
  CommitStatus last_commit_status_ = CommitStatus::kNoChanges;
  CommitFailure last_commit_failure_ = CommitFailure::kNone;
  ProviderSaver provider_saver_;
  bool edit_failed_ = false;
  bool commit_ok_ = true;
  bool restart_ok_ = true;
  RestartHandler restart_handler_;
  RestartPendingQuery restart_pending_query_;
  DisplayPreviewHooks display_preview_hooks_;
  std::string display_preview_requested_;
  uint64_t display_preview_revision_ = 0;
  uint64_t display_preview_capability_revision_ = 0;
  bool display_keep_ok_ = false;
  bool unhide_songs_ok_ = false;
};

}  // namespace rb_blitz::settings
