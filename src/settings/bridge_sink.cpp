// SPDX-License-Identifier: GPL-2.0-only
// rb_blitz - ReXGlue Recompiled Project
//
// The implementation of src/settings/bridge_sink.h - see that file for why the channel has two
// stores and which rows go to which.

#include "settings/bridge_sink.h"

#include <cstdio>
#include <algorithm>
#include <string>
#include <utility>

#include "profile/input_rows.h"
#include "profile/face_buttons.h"
#include "settings/schema.h"
#include "settings/resolution_profiles.h"

namespace rb_blitz::settings {
namespace {

using bridge::Status;
using bridge::WireValue;

// NB: `ValueKind` is deliberately *not* pulled in here: the two vocabularies both spell it, and the
// whole point of this file is that they meet in exactly one place. `ValueKind::kX` below is the
// settings model's; the wire's is always written `bridge::ValueKind::kX`.

std::string ResolutionText(const Value& value) {
  if (IsAutoResolution(value)) return "auto";
  return std::to_string(value.width) + "x" + std::to_string(value.height);
}

bool IsDesktopDynamicMode(const Service* service) {
  if (!service) return false;
  const auto* descriptor = service->DescriptorFor(SettingId::kMobileRenderScaleMode);
  return descriptor && std::any_of(descriptor->choices.begin(), descriptor->choices.end(),
      [](const Choice& choice) { return choice.token == "off"; });
}

bool DesktopAdaptiveAvailable(const Service* service) {
  if (!IsDesktopDynamicMode(service)) return false;
  const auto basis = service->ResolutionProfileDisplay();
  for (const auto id : {SettingId::kInterfaceResolution, SettingId::kGameplayResolution})
    if (ProfileResolution(service->EffectiveValue(id).text, basis).height > 720) return true;
  return false;
}

}  // namespace

// ------------------------------------------------------------------------------------------------
// wire <-> model
// ------------------------------------------------------------------------------------------------

bool WireFromModelValue(const Value& value, WireValue* out) {
  switch (value.kind) {
    case ValueKind::kBool:
      *out = WireValue::Bool(value.boolean);
      return true;
    case ValueKind::kInt:
      *out = WireValue::Int(value.integer);
      return true;
    case ValueKind::kEnum:
    case ValueKind::kString:
      if (value.text.empty()) {
        return false;
      }
      *out = WireValue::Text(value.text);
      return true;
    case ValueKind::kResolution:
      *out = WireValue::Text(ResolutionText(value));
      return true;
    case ValueKind::kList:
      *out = WireValue::List(value.list);
      return true;
    default:
      return false;
  }
}

bool ModelValueFromWire(const Descriptor& descriptor, const WireValue& wire, Value* out) {
  switch (descriptor.value_kind) {
    case ValueKind::kBool:
      if (wire.kind != bridge::ValueKind::kBool) {
        return false;
      }
      out->kind = ValueKind::kBool;
      out->boolean = wire.boolean;
      return true;
    case ValueKind::kInt:
      if (wire.kind != bridge::ValueKind::kInt || wire.integer < INT32_MIN || wire.integer > INT32_MAX) {
        return false;
      }
      out->kind = ValueKind::kInt;
      out->integer = static_cast<int32_t>(wire.integer);
      return true;
    case ValueKind::kEnum:
    case ValueKind::kString:
      if (wire.kind != bridge::ValueKind::kText) {
        return false;
      }
      // The row's own choice set decides: a token it does not describe is refused rather than
      // stored, which is the same rule `Service::Set` applies to an out-of-list enum.
      return schema::ParseTokenToValue(descriptor, wire.text, out);
    case ValueKind::kResolution:
      if (wire.kind != bridge::ValueKind::kText) {
        return false;
      }
      return schema::ParseTokenToValue(descriptor, wire.text, out);
    case ValueKind::kList:
      if (wire.kind != bridge::ValueKind::kList) {
        return false;
      }
      out->kind = ValueKind::kList;
      out->list = wire.list;
      return true;
    default:
      return false;
  }
}

bool WireValuesEqual(const WireValue& lhs, const WireValue& rhs) {
  if (lhs.kind != rhs.kind) {
    return false;
  }
  switch (lhs.kind) {
    case bridge::ValueKind::kNone:
      return true;
    case bridge::ValueKind::kBool:
      return lhs.boolean == rhs.boolean;
    case bridge::ValueKind::kInt:
      return lhs.integer == rhs.integer;
    case bridge::ValueKind::kText:
      return lhs.text == rhs.text;
    case bridge::ValueKind::kList:
      return lhs.list == rhs.list;
  }
  return false;
}

// ------------------------------------------------------------------------------------------------
// the sink
// ------------------------------------------------------------------------------------------------

// The reason tokens the save-error panel asks for. Spelled here, next to the state that answers
// them, and one string per reason so the two halves cannot drift (`kNone` is not asked for: a
// commit that succeeded has nothing to explain).
const char* ServiceSink::CommitFailureToken(const CommitFailure failure) {
  switch (failure) {
    case CommitFailure::kNone: return "none";
    case CommitFailure::kNotWritable: return "not_writable";
    case CommitFailure::kProvider: return "provider";
    case CommitFailure::kConflict: return "conflict";
    case CommitFailure::kOther: return "other";
  }
  return "other";
}

bool ServiceSink::IsLocalToken(const std::string_view token) const {
  if (token == kProviderGateToken) {
    return true;  // P5b's gate: a view of the adapter's readiness, not a row
  }
  const SettingId id = schema::IdForToken(token);
  if (id == SettingId::kUnknown) {
    return false;  // not a row of this build: refused rather than staged into nothing
  }
  if (IsAction(id)) {
    return true;
  }
  // The provider's own rows: its file is their source of truth and P6's write-through persists
  // them, so the service must not also claim to own them.
  return IsProviderFileRow(id) && (!service_ || !service_->has_provider_sink());
}

Value ServiceSink::CurrentValue(const SettingId id) const {
  if (id == SettingId::kMobileRenderScaleMode && IsDesktopDynamicMode(service_) &&
      !DesktopAdaptiveAvailable(service_))
    return Value{.kind = ValueKind::kEnum, .text = "off"};
  const auto staged = staged_.find(id);
  if (staged != staged_.end()) {
    return staged->second;
  }
  if (!service_) return Value{};
  if (const auto baseline = menu_baseline_.find(id); baseline != menu_baseline_.end())
    return baseline->second;
  // Keep Auto selected in the menu while boot uses its resolved pixel dimensions.
  if (id == SettingId::kResolution && !service_->IsOverridden(id) &&
      IsAutoResolution(service_->RequestedValue(id))) return service_->RequestedValue(id);
  return service_->EffectiveValue(id);
}

bool ServiceSink::EnsureTransaction(bridge::Response* response) {
  if (txn_ != 0) {
    return true;
  }
  if (service_ == nullptr) {
    response->status = Status::kUnsupported;
    response->message = "no settings service is installed";
    return false;
  }
  txn_ = service_->BeginEdit(service_->revision());
  if (txn_ == 0) {
    response->status = Status::kStaleRequest;
    response->message = "the settings service refused a transaction at this revision";
    return false;
  }
  return true;
}

bridge::Response ServiceSink::Handle(const bridge::Request& request) {
  bridge::Response response;
  response.version = bridge::kProtocolVersion;
  response.request_id = request.request_id;
  Status status = Status::kOk;

  switch (request.op) {
    case bridge::Op::kSnapshot: {
      // The one-bit channel cannot carry a snapshot; the read half is the membership probe
      // (`Matches`). This answers with the size of what the sink holds and says which store it is.
      const size_t rows = service_ != nullptr ? service_->descriptors().size() : 0;
      response.value = WireValue::Int(static_cast<int64_t>(rows + local_.size()));
      response.message = service_ != nullptr ? "native settings service" : "no service";
      break;
    }
    case bridge::Op::kBeginEdit: {
      if (pending_face_inversion_) {
        status = Status::kInvalid;
        response.message = "resolve the controller layout choice before opening another edit";
        break;
      }
      edit_failed_ = false;
      if (service_ == nullptr) {
        status = Status::kUnsupported;
        response.message = "no settings service is installed";
        break;
      }
      // The guest may name a base revision (`i:<n>`); without one the service's current revision
      // is the base, and a revision the service has moved past is refused by `BeginEdit` itself.
      const uint64_t base = request.value.kind == bridge::ValueKind::kInt
                                ? static_cast<uint64_t>(request.value.integer)
                                : service_->revision();
      txn_ = service_->BeginEdit(base);
      if (txn_ == 0) {
        status = Status::kStaleRequest;
        response.message = "the base revision is not the current one";
      } else {
        staged_.clear();
        staged_local_.clear();
        staged_base_.clear();
        staged_token_.clear();
        response.message = "edit begun";
      }
      break;
    }
    case bridge::Op::kSet: {
      if (pending_face_inversion_) {
        status = Status::kInvalid;
        response.message = "resolve the controller layout choice first";
        break;
      }
      if (request.setting == "controller.layout_choice") {
        if (!commit_ok_ && (txn_ != 0 || edit_failed_)) {
          bridge::Request cancel;
          cancel.op = bridge::Op::kCancelEdit;
          Handle(cancel);
        }
        if (!service_ || txn_ != 0 || linked_plan_ || !staged_local_.empty() || input_staged_ ||
            CurrentValue(SettingId::kButtonLayoutMode).text != "manual" ||
            request.value.kind != bridge::ValueKind::kText) {
          status = Status::kInvalid;
          response.message = "select a controller layout in Manual mode";
          break;
        }
        const bool is_switch = profile::SwitchFaceOrder(request.value.text);
        auto set = request;
        set.request_id = 0;
        set.setting = "controller.scheme";
        const auto result = Handle(set);
        status = result.status;
        response.message = result.message;
        if (status == Status::kOk && CurrentValue(SettingId::kInvertFaceButtons).boolean != is_switch)
          pending_face_inversion_ = is_switch;
        break;
      }
      constexpr std::string_view linked_prefix = "linked.";
      if (request.setting.starts_with(linked_prefix)) {
        linked_plan_.reset();
        // After a failed save the old transaction is still staged. A new UI action must plan
        // from the last saved values, rather than merge an unconfirmed change into that retry.
        if (!commit_ok_ && (txn_ != 0 || !staged_local_.empty() || input_staged_)) {
          bridge::Request cancel;
          cancel.op = bridge::Op::kCancelEdit;
          Handle(cancel);
        }
        const std::string token = request.setting.substr(linked_prefix.size());
        if (!service_ || !dependencies::Contains(token) ||
            request.value.kind != bridge::ValueKind::kBool || txn_ != 0 ||
            !staged_local_.empty() || input_staged_) {
          status = Status::kInvalid;
          response.message = "invalid linked setting or another edit is pending";
          break;
        }
        auto plan = dependencies::Prepare(token, request.value.boolean, [this](std::string_view field) {
          bridge::Request probe;
          probe.setting = field;
          probe.value = WireValue::Bool(true);
          return Matches(probe);
        });
        if (plan.confirmation) {
          linked_revision_ = service_->revision();
          linked_capability_revision_ = service_->capability_revision();
          linked_plan_ = std::move(plan);
          response.message = "linked settings need confirmation; nothing staged";
        } else {
          auto actual = request;
          actual.request_id = 0;
          actual.setting = token;
          const auto result = Handle(actual);
          status = result.status;
          response.message = result.message;
        }
        break;
      }
      if (linked_plan_) {
        status = Status::kInvalid;
        response.message = "confirm or cancel the linked change first";
        break;
      }
      if (request.setting.empty()) {
        status = Status::kInvalid;
        response.message = "a set needs a setting token";
        break;
      }
      // P7: the Controls switches are kept by the input store (they are the controller profile's
      // `[settings]` rows). A binding row is never set through `set`: Assign goes through the
      // capture op, Reset through `bind-reset`. Only the two device gates are switches now (P2 of
      // the interface/gameplay mapping restructure plan, D3); the retired `input.custom_*` tokens
      // no longer parse, so they fall through to the binding-row refusal below.
      if (input_store_ != nullptr && input_store_->IsToken(request.setting)) {
        if (profile::ParseInputRowToken(request.setting).kind ==
                profile::InputRowKind::kKeyboardSupport ||
            profile::ParseInputRowToken(request.setting).kind ==
                profile::InputRowKind::kMouseSupport) {
          if (request.value.kind != bridge::ValueKind::kBool) {
            status = Status::kInvalid;
            response.message = "a switch takes a boolean";
            break;
          }
          std::string why;
          if (!input_store_->StageBool(request.setting, request.value.boolean, &why)) {
            status = Status::kInvalid;
            response.message = why.empty() ? "the switch was refused" : why;
            break;
          }
          input_staged_ = true;
          response.message = "staged (controller profile)";
          break;
        }
        status = Status::kInvalid;
        response.message = "a binding row is assigned through capture, not set";
        break;
      }
      if (request.setting.starts_with("input.")) {
        status = Status::kInvalid;
        response.message = "this build does not describe that input row";
        break;
      }
      if (IsLocalToken(request.setting)) {
        if (request.setting != kProviderGateToken) {
          // A row the provider owns still validates its *kind* here: the descriptor is ours even
          // when the value's home is the provider's file, so a wrong-kind write is refused now
          // rather than by the provider's writer later.
          const schema::SchemaRow* local_row =
              schema::FindRow(schema::IdForToken(request.setting));
          Value parsed;
          if (local_row == nullptr ||
              !ModelValueFromWire(local_row->descriptor, request.value, &parsed)) {
            status = Status::kInvalid;
            response.message = "the value is not the kind this row takes";
            break;
          }
        }
        staged_local_[request.setting] = request.value;
        response.message = request.setting == kProviderGateToken
                               ? "staged (this build keeps the gate itself)"
                               : "staged (kept by this build, not by settings.toml)";
        break;
      }
      constexpr std::string_view member_prefix = "interface.hidden_main_menu.";
      const bool member = request.setting.starts_with(member_prefix);
      const SettingId id = member ? SettingId::kHiddenMainMenu : schema::IdForToken(request.setting);
      const schema::SchemaRow* row = schema::FindRow(id);
      if (row == nullptr) {
        status = Status::kInvalid;
        response.message = "this build does not describe that setting";
        break;
      }
      if (IsAction(id)) {
        status = Status::kInvalid;
        response.message = "that row is an action; invoke it instead of setting it";
        break;
      }
      if (id == SettingId::kDisplay) {
        status = Status::kInvalid;
        response.message = "window mode changes require display preview and Keep";
        break;
      }
      // Releases can replace the enum choices from the base schema.
      const auto* descriptor = service_ ? service_->DescriptorFor(id) : &row->descriptor;
      Value value;
      if (member && (request.value.kind != bridge::ValueKind::kBool ||
                     request.setting.size() == member_prefix.size())) {
        status = Status::kInvalid;
        response.message = "a menu member needs a token and a boolean";
        break;
      }
      if (member) {
        value = CurrentValue(id);
        value.kind = ValueKind::kList;
        const std::string token = request.setting.substr(member_prefix.size());
        std::erase(value.list, token);
        if (request.value.boolean) value.list.push_back(token);
      } else if (!descriptor || !ModelValueFromWire(*descriptor, request.value, &value)) {
        status = Status::kInvalid;
        response.message = "the value is not the kind this row takes";
        break;
      }
      if (!EnsureTransaction(&response)) {
        status = response.status;
        break;
      }
      const ValidationResult valid =
          service_->Set(txn_, id, value, service_->capability_revision());
      if (!valid.ok) {
        status = Status::kInvalid;
        response.message = valid.reason_key.empty() ? "refused" : valid.reason_key;
        break;
      }
      // What the row held *before* this session touched it, so the commit can tell a real change
      // from a value written back unchanged (P9's no-op rule). The service reports what the
      // transaction touched; the values are ours to compare. The *token spelling the guest used* is
      // kept too, so the log line and the hot-apply lookup see the screen's own name
      // ("general.dlc_menu_songs") rather than a second spelling of it.
      staged_base_.insert({id, CurrentValue(id)});
      staged_token_[id] = member ? "interface.hidden_main_menu" : request.setting;
      staged_[id] = std::move(value);
      // Refresh Songs has one visible preference. Clear the competing legacy hide-list bit in
      // the same transaction, preserving every other hidden row (including legacy defaults).
      if (id == SettingId::kRefreshMusicLibrary) {
        Value hidden = CurrentValue(SettingId::kHiddenMainMenu);
        hidden.kind = ValueKind::kList;
        std::erase(hidden.list, "splash_dlc");
        const auto valid_hidden = service_->Set(txn_, SettingId::kHiddenMainMenu, hidden,
                                               service_->capability_revision());
        if (!valid_hidden.ok) {
          status = Status::kInvalid;
          response.message = valid_hidden.reason_key;
          break;
        }
        staged_base_.insert({SettingId::kHiddenMainMenu, CurrentValue(SettingId::kHiddenMainMenu)});
        staged_token_[SettingId::kHiddenMainMenu] = "interface.hidden_main_menu";
        staged_[SettingId::kHiddenMainMenu] = std::move(hidden);
      }
      // A saved explicit list remains authoritative even when it happens to equal the old
      // compiled defaults. Keep the legacy master in sync rather than exposing another switch.
      if (id == SettingId::kHiddenMainMenu || id == SettingId::kRefreshMusicLibrary) {
        Value master;
        master.kind = ValueKind::kBool;
        master.boolean = true;
        const auto valid_master = service_->Set(txn_, SettingId::kHideMainMenu, master,
                                               service_->capability_revision());
        if (!valid_master.ok) {
          status = Status::kInvalid;
          response.message = valid_master.reason_key;
          break;
        }
        staged_base_.insert({SettingId::kHideMainMenu, CurrentValue(SettingId::kHideMainMenu)});
        staged_token_[SettingId::kHideMainMenu] = "interface.hide_main_menu";
        staged_[SettingId::kHideMainMenu] = master;
      }
      response.message = "staged";
      break;
    }
    case bridge::Op::kCancelField: {
      const SettingId id = schema::IdForToken(request.setting);
      if (IsLocalToken(request.setting)) {
        staged_local_.erase(request.setting);
        response.message = "field restored";
        break;
      }
      if (service_ == nullptr || txn_ == 0 || id == SettingId::kUnknown) {
        response.message = "field restored";
        break;
      }
      staged_.erase(id);
      const Value back = service_->CancelField(txn_, id);
      WireValue wire;
      if (WireFromModelValue(back, &wire)) {
        response.value = wire;
      }
      response.message = "field restored";
      break;
    }
    case bridge::Op::kCancelEdit: {
      restore_profile_.clear();
      restore_defaults_staged_ = false;
      last_commit_restored_defaults_ = false;
      linked_plan_.reset();
      pending_face_inversion_.reset();
      edit_failed_ = false;
      staged_.clear();
      staged_local_.clear();
      staged_base_.clear();
      staged_token_.clear();
      if (service_ != nullptr && txn_ != 0) {
        service_->Cancel(txn_);
      }
      txn_ = 0;
      response.message = "edit cancelled";
      break;
    }
    case bridge::Op::kCommit: {
      if (linked_plan_ || pending_face_inversion_) {
        status = Status::kInvalid;
        commit_ok_ = false;
        response.message = "the pending choice needs confirmation";
        break;
      }
      last_commit_changes_.clear();
      last_commit_restored_defaults_ = restore_defaults_staged_;
      restore_defaults_staged_ = false;
      if (edit_failed_) {
        if (service_ && txn_) service_->Cancel(txn_);
        txn_ = 0;
        staged_.clear(); staged_base_.clear(); staged_token_.clear(); staged_local_.clear();
        edit_failed_ = false;
        commit_ok_ = false;
        last_commit_durable_ = false;
        last_commit_requires_restart_ = false;
        last_commit_status_ = CommitStatus::kInvalid;
        last_commit_failure_ = CommitFailure::kOther;
        status = Status::kInvalid;
        response.message = "the edit was refused; nothing saved";
        break;
      }
      // P7: the input store commits its staged rows through the profile's own surgical save and
      // publishes the new binding snapshot. It is committed first so a settings failure cannot
      // leave a half-applied Controls edit behind; a failure here refuses the whole commit.
      bool input_ok = true;
      bool input_committed = false;
      std::string input_error;
      if (input_store_ != nullptr && input_staged_) {
        input_ok = last_commit_restored_defaults_
                       ? input_store_->CommitForRestart(&input_error)
                       : input_store_->Commit(&input_error);
        input_committed = input_ok;
        if (!input_ok) {
          last_commit_durable_ = false;
          last_commit_requires_restart_ = false;
          last_commit_status_ = CommitStatus::kIoError;
          last_commit_failure_ = CommitFailure::kNotWritable;
          commit_ok_ = false;
          status = Status::kIoError;
          response.message = input_error.empty() ? "the controller profile could not be saved"
                                                 : input_error;
          break;
        }
        input_staged_ = false;
      }
      CommitResult result;
      if (service_ != nullptr && txn_ != 0) {
        result = service_->Commit(txn_);
      }
      if (result.status == CommitStatus::kSaved || result.status == CommitStatus::kNoChanges) txn_ = 0;
      last_commit_status_ = result.status;
      saved_revision_ = result.status == CommitStatus::kNoChanges && service_
                            ? service_->revision() : result.saved_revision;
      last_commit_durable_ = result.status == CommitStatus::kSaved;
      last_commit_requires_restart_ = result.restart_required ||
                                      (last_commit_restored_defaults_ && result.status == CommitStatus::kSaved);
      bool local_saved = true;
      bool local_provider_failed = false;
      std::map<std::string, WireValue> provider_changes;
      for (const auto& [token, value] : staged_local_) {
        if (token == kProviderGateToken) continue;
        const auto old = local_.find(token);
        if (old == local_.end() || !WireValuesEqual(old->second, value))
          provider_changes[token] = value;
      }
      if (provider_saver_ && !provider_changes.empty() &&
          (result.status == CommitStatus::kSaved || result.status == CommitStatus::kNoChanges)) {
        std::string error;
        local_saved = provider_saver_(provider_changes, &error);
        if (!local_saved) {
          result.status = last_commit_durable_ ? CommitStatus::kPartial : CommitStatus::kIoError;
          result.errors.push_back(error);
          local_provider_failed = true;
        } else {
          last_commit_durable_ = true;
          last_commit_requires_restart_ = true;
          saved_revision_ = service_ ? service_->revision() : 0;
        }
      }
      // What the service really wrote, filtered by P9's no-op rule: a row whose value did not move
      // is not reported, so a commit cannot re-apply a hot row for a session that changed nothing
      // (the test that matters is the change-then-revert case the plan §5.4 calls a no-op). Then the
      // provider's own rows, whose commit is the write-through the caller performs next
      // (`PersistProviderRows`) - that is what makes the provider's portion durable.
      //
      // The session's own record is cleared only *after* it is read: `staged_base_` is the value
      // each row held before the edit, and it is what tells a real change from a write-back.
      if (service_ != nullptr && (result.status == CommitStatus::kSaved || result.status == CommitStatus::kPartial)) {
        for (const auto& [id, value] : staged_) menu_baseline_.erase(id);
        for (const auto& entry : service_->last_commit_changes()) {
          const auto base = staged_base_.find(entry.first);
          if (base != staged_base_.end() && ValueEquals(base->second, entry.second)) {
            continue;
          }
          const auto token = staged_token_.find(entry.first);
          last_commit_changes_.push_back(token != staged_token_.end()
                                             ? token->second
                                             : std::string(SettingIdToken(entry.first)));
        }
      }
      if (result.status == CommitStatus::kSaved || result.status == CommitStatus::kNoChanges) {
        staged_.clear();
        staged_base_.clear();
        staged_token_.clear();
      }
      for (auto& entry : staged_local_) {
        if (!local_saved || (result.status != CommitStatus::kSaved &&
                             result.status != CommitStatus::kNoChanges)) continue;
        const auto before = local_.find(entry.first);
        const bool changed = before == local_.end() || !WireValuesEqual(before->second, entry.second);
        local_[entry.first] = entry.second;
        if (changed) {
          last_commit_changes_.push_back(entry.first);
        }
      }
      if (result.status == CommitStatus::kSaved || result.status == CommitStatus::kNoChanges)
        staged_local_.clear();
      switch (result.status) {
        case CommitStatus::kSaved:
        case CommitStatus::kNoChanges:
          status = Status::kOk;
          last_commit_failure_ = CommitFailure::kNone;
          break;
        case CommitStatus::kConflict:
          status = Status::kConflict;
          last_commit_failure_ = CommitFailure::kConflict;
          break;
        case CommitStatus::kInvalid:
          status = Status::kInvalid;
          last_commit_failure_ = CommitFailure::kOther;
          break;
        case CommitStatus::kPartial:
          // One part is durable and one is not. The guest cannot express "partly", and saying
          // "saved" would be a lie the menu cannot see, so it is an error whose message names the
          // state (plan §6.3: never a blanket "nothing was saved"). The service reports `kPartial`
          // for one reason only - the provider's half of the commit did not land - so the panel can
          // say which half that was.
          status = Status::kIoError;
          last_commit_failure_ = CommitFailure::kProvider;
          for (const std::string& error : result.errors) {
            if (response.message.empty()) {
              response.message = error;
            } else {
              response.message += "; " + error;
            }
          }
          if (response.message.empty()) {
            response.message = "part of the commit is durable and part is not";
          }
          break;
        case CommitStatus::kIoError:
          status = Status::kIoError;
          // The settings file itself could not be written: this is the one case the "check that the
          // settings folder is writable" text is true of. A failure of the *provider's* own file
          // arrives here too when nothing was durable yet, and it is named as what it is.
          last_commit_failure_ =
              local_provider_failed ? CommitFailure::kProvider : CommitFailure::kNotWritable;
          for (const std::string& error : result.errors) {
            if (!response.message.empty()) {
              response.message += "; ";
            }
            response.message += error;
          }
          break;
      }
      if (status == Status::kOk && response.message.empty()) {
        response.value = WireValue::Bool(true);
        response.message = result.status == CommitStatus::kNoChanges && !input_committed
                               ? "nothing to commit"
                               : "committed";
      }
      if (input_committed && result.status == CommitStatus::kNoChanges) {
        // The profile save is the durable half of this commit even though settings.toml had
        // nothing to write.
        last_commit_durable_ = true;
        saved_revision_ = service_ ? service_->revision() : 0;
      }
      if (status == Status::kOk && last_commit_restored_defaults_ &&
          (last_commit_durable_ || input_committed)) {
        last_commit_requires_restart_ = true;
        restore_restart_pending_ = true;
      }
      commit_ok_ = status == Status::kOk;
      last_commit_status_ = result.status;
      // A journal this commit had to set aside is reported exactly once, through the commit's own
      // message (the guest only reads `commit.ok`, so nothing on screen changes): otherwise the park
      // would be invisible, which is how the failure that caused it stayed hidden for a day.
      if (service_ != nullptr) {
        const std::string note = service_->TakeRecoveryNote();
        if (!note.empty()) {
          response.message += response.message.empty() ? note : "; " + note;
        }
      }
      // Sticky for the session (owner decision, 2026-10-13): a durable commit that needs a
      // restart sets the prompt's state once, and it stays set until the process restarts.
      if (commit_ok_ && last_commit_requires_restart_) restart_pending_ = true;
      break;
    }
    case bridge::Op::kInvoke: {
      if (request.setting == "settings.restore_defaults" ||
          request.setting == "settings.restore_recommended" ||
          request.setting == "settings.restore_vanilla") {
        const std::string profile = request.setting == "settings.restore_vanilla" ? "vanilla" : "recommended";
        if (txn_ != 0 && last_commit_restored_defaults_ && !edit_failed_ &&
            restore_profile_ == profile) {
          restore_defaults_staged_ = true;
          response.message = "default settings ready to retry";
          break;
        }
        if (service_ == nullptr || txn_ != 0 || input_staged_ || !staged_local_.empty() ||
            linked_plan_ || !display_preview_requested_.empty()) {
          status = Status::kInvalid;
          response.message = "finish the current edit before restoring defaults";
          edit_failed_ = true;
          break;
        }
        if (!EnsureTransaction(&response)) {
          status = response.status;
          edit_failed_ = true;
          break;
        }
        const ValidationResult staged = service_->StageRestore(txn_, profile == "vanilla"
            ? Service::RestoreProfile::kVanilla : Service::RestoreProfile::kRecommended);
        if (!staged.ok) {
          status = Status::kInvalid;
          response.message = staged.reason_key;
          edit_failed_ = true;
          break;
        }
        for (const FieldState& field : service_->GetSnapshot().fields) {
          if (ValueEquals(field.requested, field.pending)) continue;
          staged_base_[field.id] = field.requested;
          staged_token_[field.id] = std::string(SettingIdToken(field.id));
          staged_[field.id] = field.pending;
        }
        if (input_store_) {
          std::string why;
          bool input_changed = false;
          for (const char* token : {"input.keyboard_support", "input.mouse_support"}) {
            const bool was_default = input_store_->Matches(token, true);
            if (was_default) continue;
            if (input_store_->StageBool(token, true, &why)) {
              input_changed = true;
              continue;
            }
            // A higher-priority source owns this switch; leave its saved value alone.
          }
          for (const char* token : {"input.reset.general", "input.reset.music",
                                    "input.reset.controller", "input.reset.keyboard_mouse"}) {
            input_changed |= input_store_->Matches(token, true);
            if (input_store_->StageResetAll(token, &why)) continue;
            status = Status::kInvalid;
            response.message = why;
            edit_failed_ = true;
            break;
          }
          if (status == Status::kOk) input_staged_ = input_changed;
        }
        if (status != Status::kOk) break;
        restore_profile_ = profile;
        restore_defaults_staged_ = true;
        response.message = profile + " settings staged";
        break;
      }
      constexpr std::string_view preview_prefix = "display.preview.";
      if (request.setting.starts_with(preview_prefix)) {
        display_keep_ok_ = false;
        const std::string mode = request.setting.substr(preview_prefix.size());
        const Descriptor* display = service_ ? service_->DescriptorFor(SettingId::kDisplay) : nullptr;
        const bool offered = display && display->availability == Availability::kVisible &&
            std::any_of(display->choices.begin(), display->choices.end(),
                        [&](const Choice& choice) { return choice.token == mode; });
        if (!service_ || !display_preview_hooks_.begin || !display_preview_hooks_.active ||
            txn_ != 0 || !staged_local_.empty() || input_staged_ ||
            service_->IsOverridden(SettingId::kDisplay) ||
            !offered) {
          status = Status::kInvalid;
          response.message = "display preview is unavailable or an edit is pending";
          break;
        }
        if (display_preview_hooks_.active()) {
          status = Status::kConflict;
          response.message = "a display preview is already active";
          break;
        }
        std::string why;
        if (!display_preview_hooks_.begin(mode, &why)) {
          status = Status::kIoError;
          response.message = why.empty() ? "display switch was refused" : why;
          break;
        }
        display_preview_requested_ = mode;
        display_preview_revision_ = service_->revision();
        display_preview_capability_revision_ = service_->capability_revision();
        response.message = "display preview active; choose Keep or Revert";
        break;
      }
      if (request.setting == "display.revert") {
        if (!display_preview_hooks_.revert) {
          status = Status::kUnsupported;
          response.message = "display preview is unavailable";
          break;
        }
        std::string why;
        if (!display_preview_hooks_.revert(&why)) {
          status = Status::kIoError;
          response.message = why.empty() ? "display rollback failed" : why;
          break;
        }
        display_preview_requested_.clear();
        display_keep_ok_ = false;
        response.message = "previous display mode restored";
        break;
      }
      if (request.setting == "display.keep") {
        display_keep_ok_ = false;
        if (!service_ || !display_preview_hooks_.keep || !display_preview_hooks_.active ||
            !display_preview_hooks_.active() || display_preview_requested_.empty()) {
          status = Status::kInvalid;
          response.message = "no active display preview";
          break;
        }
        if (service_->revision() != display_preview_revision_ ||
            service_->capability_revision() != display_preview_capability_revision_ ||
            service_->IsOverridden(SettingId::kDisplay)) {
          std::string rollback_error;
          const bool reverted = display_preview_hooks_.revert &&
                                display_preview_hooks_.revert(&rollback_error);
          status = Status::kStaleRequest;
          response.message = reverted
              ? "display capabilities or saved settings changed; preview reverted"
              : "display capabilities or saved settings changed; display rollback failed: " +
                    rollback_error;
          break;
        }
        Value requested;
        requested.kind = ValueKind::kEnum;
        requested.text = display_preview_requested_;
        std::string why;
        const bool kept = display_preview_hooks_.keep(
            [&](std::string* save_error) {
              const uint64_t txn = service_->BeginEdit(display_preview_revision_);
              if (!txn) {
                if (save_error) *save_error = "display save revision changed";
                return false;
              }
              const ValidationResult valid = service_->Set(
                  txn, SettingId::kDisplay, requested, display_preview_capability_revision_);
              if (!valid.ok) {
                service_->Cancel(txn);
                if (save_error) *save_error = valid.reason_key;
                return false;
              }
              const CommitResult committed = service_->Commit(txn);
              if (committed.status != CommitStatus::kSaved &&
                  committed.status != CommitStatus::kNoChanges) {
                service_->Cancel(txn);
                if (save_error) {
                  *save_error = committed.errors.empty() ? "display save failed"
                                                          : committed.errors.front();
                }
                return false;
              }
              last_commit_durable_ = true;
              saved_revision_ = service_->revision();
              last_commit_status_ = committed.status;
              return true;
            }, &why);
        if (!kept) {
          status = Status::kIoError;
          response.message = why.empty() ? "display preview was not confirmed" : why;
          break;
        }
        display_keep_ok_ = true;
        commit_ok_ = true;
        last_commit_failure_ = CommitFailure::kNone;
        if (display_preview_hooks_.applied)
          display_preview_hooks_.applied(requested, service_->revision());
        display_preview_requested_.clear();
        response.message = "display mode saved and applied";
        break;
      }
      if (request.setting == "controller.capture_cancel" ||
          request.setting == "controller.capture_confirm") {
        std::string why;
        const bool accept = request.setting == "controller.capture_confirm";
        const bool resolved = input_store_ && input_store_->ResolvePendingControllerCapture(accept, &why);
        if (accept) {
          commit_ok_ = resolved;
          last_commit_failure_ = resolved ? CommitFailure::kNone : CommitFailure::kNotWritable;
        }
        if (!resolved) {
          status = Status::kIoError;
          response.message = why.empty() ? "controller binding confirmation failed" : why;
        } else {
          response.message = accept ? "controller binding saved" : "controller binding cancelled";
        }
        break;
      }
      if (request.setting == "controller.face_order_cancel") {
        if (pending_face_inversion_) {
          bridge::Request cancel;
          cancel.op = bridge::Op::kCancelEdit;
          Handle(cancel);
        }
        response.message = "controller layout choice dismissed";
        break;
      }
      if (request.setting == "controller.face_order_resolve") {
        const auto invert = std::exchange(pending_face_inversion_, std::nullopt);
        if (!invert || txn_ == 0 || request.value.kind != bridge::ValueKind::kBool) {
          status = Status::kInvalid;
          edit_failed_ = true;
          response.message = "no controller layout choice to apply";
          break;
        }
        if (request.value.boolean) {
          bridge::Request set;
          set.op = bridge::Op::kSet;
          set.setting = "controller.invert_face_buttons";
          set.value = WireValue::Bool(*invert);
          const auto result = Handle(set);
          status = result.status;
          response.message = result.message;
        }
        break;
      }
      if (request.setting == "linked.cancel") {
        linked_plan_.reset();
        response.message = "linked change cancelled; nothing saved";
        break;
      }
      if (request.setting == "linked.confirm") {
        auto plan = std::move(linked_plan_);
        linked_plan_.reset();
        if (!plan || !service_ || service_->revision() != linked_revision_ ||
            service_->capability_revision() != linked_capability_revision_) {
          status = Status::kStaleRequest;
          edit_failed_ = true;
          response.message = "the linked change is missing or stale; review it again";
          break;
        }
        for (const auto& change : plan->changes) {
          bridge::Request set;
          set.op = bridge::Op::kSet;
          set.setting = change.token;
          set.value = WireValue::Bool(change.value);
          const auto result = Handle(set);
          if (result.status == Status::kOk) continue;
          bridge::Request cancel;
          cancel.op = bridge::Op::kCancelEdit;
          Handle(cancel);
          status = result.status;
          edit_failed_ = true;
          response.message = result.message;
          break;
        }
        if (status == Status::kOk) response.message = "linked changes staged together";
        break;
      }
      const SettingId id = schema::IdForToken(request.setting);
      if (service_ == nullptr || id == SettingId::kUnknown) {
        status = Status::kUnsupported;
        response.message = "this build has no such action";
        break;
      }
      const ActionResult action = service_->Invoke(id, request.request_id);
      if (id == SettingId::kUnhideAllSongs) unhide_songs_ok_ = action.ok;
      if (!action.ok) {
        status = Status::kUnsupported;
        response.message = action.error.empty() ? "the action was refused" : action.error;
      } else {
        response.message = "action taken";
      }
      break;
    }
    case bridge::Op::kCapture: {
      if (input_store_ == nullptr || !input_store_->IsToken(request.setting)) {
        status = Status::kUnsupported;
        response.message = "this build has no in-game capture";
        break;
      }
      std::string why;
      const bool replace = request.value.kind == bridge::ValueKind::kBool && request.value.boolean;
      if (!(replace ? input_store_->BeginCaptureReplace(request.setting, &why)
                    : input_store_->BeginCapture(request.setting, &why))) {
        status = Status::kInvalid;
        response.message = why.empty() ? "capture refused" : why;
        break;
      }
      response.message = "listening";
      break;
    }
    case bridge::Op::kCaptureCancel:
      if (input_store_ != nullptr) {
        input_store_->CancelCapture();
      }
      response.message = "capture cancelled";
      break;
    case bridge::Op::kBindReset: {
      if (input_store_ == nullptr || !input_store_->IsToken(request.setting)) {
        status = Status::kUnsupported;
        response.message = "this build has no in-game bindings";
        break;
      }
      std::string why;
      if (!input_store_->StageReset(request.setting, &why)) {
        status = Status::kInvalid;
        response.message = why.empty() ? "reset refused" : why;
        break;
      }
      input_staged_ = true;
      response.message = "staged (controller profile)";
      break;
    }
    case bridge::Op::kBindResetAll: {
      if (input_store_ == nullptr || !input_store_->IsToken(request.setting)) {
        status = Status::kUnsupported;
        response.message = "this build has no in-game bindings";
        break;
      }
      std::string why;
      if (!input_store_->StageResetAll(request.setting, &why)) {
        status = Status::kInvalid;
        response.message = why.empty() ? "reset refused" : why;
        break;
      }
      input_staged_ = true;
      response.message = "staged (controller profile)";
      break;
    }
    case bridge::Op::kHelp:
      // A caption event is not an edit. In the running game the write channel hands it to the
      // overlay before the dispatcher is reached (settings_bridge_hooks.cpp `HandleRequest`), so
      // one that gets this far is a request this sink has nothing to do with - a non-edit tool or a
      // test driving the dispatcher directly. Answered, not refused, so a caption event can never
      // read as a broken row.
      response.message = "caption event (no settings change)";
      break;
    case bridge::Op::kRequestRestart: {
      // The confirmation screen decides what to draw from `snapshot/restart.ok` alone (the merged
      // screen's `Kind::kRestart` case): it writes `restart/-/-` and, when that bit is false, prints
      // its "could not restart" token into the panel's own message surface. So the bit has to be the
      // answer to *this* press - cleared first, and set only by a request that really reached the
      // coordinator. Measured defect (2026-10-14): a refusal taken before the handler ran left the
      // bit at its initial `true`, so "Restart now" did nothing **and said nothing**.
      restart_ok_ = false;
      if (service_ == nullptr || restart_handler_ == nullptr) {
        // No boot-provided handler means nothing can start a child. Refusing by name is the honest
        // answer, and it is the same bit the screen reads.
        status = Status::kUnsupported;
        response.message = "this build has no way to restart the game";
        break;
      }
      if (!commit_ok_) {
        status = Status::kInvalid;
        response.message = "settings have not been saved";
        break;
      }
      // Recorded here, acted on by the boot: the child must be started while this process is still
      // alive and with its own identity in the handoff token (§8), which is not the sink's business.
      restart_requested_ = true;
      restart_request_id_ = request.request_id;
      restart_ok_ = restart_handler_(saved_revision_, service_->revision(), request.request_id,
                                    service_->EffectiveValue(SettingId::kTarget).text,
                                    &response.message);
      if (!restart_ok_) {
        status = Status::kIoError;
        break;
      }
      response.message = "restart requested";
      break;
    }
    case bridge::Op::kUnknown:
      status = Status::kUnknownOp;
      response.message = "unknown operation";
      break;
  }

  if (request.op == bridge::Op::kSet && status != Status::kOk) edit_failed_ = true;
  response.status = status;
  // Only a request this sink actually applied is acknowledged, so a guest polling the ack cannot
  // mistake a rejection for a completed write. An id-less text request is never recorded.
  if (request.request_id != 0) {
    handled_[request.request_id] = status;
  }
  return response;
}

bool ServiceSink::Matches(const bridge::Request& request) const {
  constexpr std::string_view risk_prefix = "render_scale.risk.";
  if (request.setting.starts_with(risk_prefix)) {
    if (!service_ || !render_scale_risk_query_) return false;
    const auto id = schema::IdForToken(std::string_view(request.setting).substr(risk_prefix.size()));
    const auto* descriptor = service_->DescriptorFor(id);
    Value candidate;
    return descriptor && ModelValueFromWire(*descriptor, request.value, &candidate) &&
           render_scale_risk_query_(id, candidate);
  }
  if (request.setting == "display.preview_active")
    return WireValuesEqual(WireValue::Bool(display_preview_hooks_.active &&
                                          display_preview_hooks_.active()), request.value);
  if (request.setting == "display.keep_ok")
    return WireValuesEqual(WireValue::Bool(display_keep_ok_), request.value);
  if (request.setting == "song_management.has_hidden")
    return WireValuesEqual(WireValue::Bool(service_ && service_->HiddenSongCount() != 0), request.value);
  if (request.setting == "song_management.unhide_ok")
    return WireValuesEqual(WireValue::Bool(unhide_songs_ok_), request.value);
  if (request.setting.starts_with("application.") ||
      request.setting == "render_scale.adaptive_available" ||
      request.setting == "render_scale.desktop_available") {
    WireValue current;
    return Get(request.setting, &current) && WireValuesEqual(current, request.value);
  }
  if (request.setting == "controller.capture_pending")
    return WireValuesEqual(WireValue::Bool(input_store_ &&
                                            input_store_->HasPendingControllerCapture()),
                               request.value);
  if (request.setting == "controller.face_order_pending")
    return WireValuesEqual(WireValue::Bool(pending_face_inversion_.has_value()), request.value);
  if (request.setting == "controller.face_order_prompt")
    return pending_face_inversion_ && WireValuesEqual(
        WireValue::Text(*pending_face_inversion_ ? "switch" : "standard"), request.value);
  if (request.setting == "linked.pending")
    return WireValuesEqual(WireValue::Bool(linked_plan_.has_value()), request.value);
  if (request.setting == "linked.prompt")
    return linked_plan_ && WireValuesEqual(WireValue::Text(linked_plan_->prompt), request.value);
  if (request.setting == "restart.ok") return WireValuesEqual(WireValue::Bool(restart_ok_), request.value);
  if (request.setting == "commit.ok") return WireValuesEqual(WireValue::Bool(commit_ok_), request.value);
  if (request.setting == "commit.failed")
    return request.value.kind == bridge::ValueKind::kText &&
           request.value.text == CommitFailureToken(last_commit_failure_);
  if (request.setting == "restart.pending")
    return WireValuesEqual(WireValue::Bool(restart_pending()), request.value);
  if (request.setting == "commit.restart_required")
    return WireValuesEqual(WireValue::Bool(commit_ok_ && last_commit_requires_restart_), request.value);
  if (input_store_ != nullptr && input_store_->IsToken(request.setting)) {
    if (request.value.kind != bridge::ValueKind::kBool) {
      return false;
    }
    return input_store_->Matches(request.setting, request.value.boolean);
  }
  constexpr std::string_view prefix = "interface.hidden_main_menu.";
  if (request.setting.starts_with(prefix)) {
    const Value value = CurrentValue(SettingId::kHiddenMainMenu);
    const std::string token = request.setting.substr(prefix.size());
    return WireValuesEqual(WireValue::Bool(std::find(value.list.begin(), value.list.end(), token) !=
                                          value.list.end()), request.value);
  }
  if (IsLocalToken(request.setting)) {
    const auto staged = staged_local_.find(request.setting);
    if (staged != staged_local_.end()) {
      return WireValuesEqual(staged->second, request.value);
    }
    const auto found = local_.find(request.setting);
    return found != local_.end() && WireValuesEqual(found->second, request.value);
  }
  const SettingId id = schema::IdForToken(request.setting);
  if (id == SettingId::kUnknown) {
    return false;
  }
  WireValue current;
  if (!WireFromModelValue(CurrentValue(id), &current)) {
    return false;
  }
  return WireValuesEqual(current, request.value);
}
bool ServiceSink::Acknowledged(const uint64_t request_id) const {
  const auto found = handled_.find(request_id);
  return found != handled_.end() && found->second == Status::kOk;
}

bool ServiceSink::Get(const std::string_view setting, WireValue* out) const {
  if (setting == "render_scale.desktop_available") {
    if (out) *out = WireValue::Bool(DesktopAdaptiveAvailable(service_));
    return true;
  }
  if (setting == "render_scale.adaptive_available") {
    // The presets use fixed tiers until device telemetry is qualified.
    if (out) *out = WireValue::Bool(false);
    return true;
  }
  constexpr std::string_view application_prefix = "application.";
  if (service_ && setting.starts_with(application_prefix)) {
    const std::string_view query = setting.substr(application_prefix.size());
    const auto dot = query.find('.');
    if (dot == std::string_view::npos) return false;
    const SettingId id = schema::IdForToken(query.substr(dot + 1));
    for (const FieldState& field : service_->GetSnapshot().fields) {
      if (field.id != id) continue;
      if (out == nullptr) return true;
      if (query.substr(0, dot) == "pending") {
        *out = WireValue::Bool(field.application_phase != ApplyPhase::kApplied);
        return true;
      }
      if (query.substr(0, dot) == "boundary") {
        *out = WireValue::Text(std::string(ApplyBoundaryToken(field.application_boundary)));
        return true;
      }
      if (query.substr(0, dot) == "phase") {
        *out = WireValue::Text(std::string(ApplyPhaseToken(field.application_phase)));
        return true;
      }
      if (query.substr(0, dot) == "running") return WireFromModelValue(field.running, out);
      return false;
    }
    return false;
  }
  if (input_store_ != nullptr && input_store_->IsToken(setting)) {
    if (out != nullptr) {
      *out = WireValue::Bool(input_store_->Matches(setting, true));
    }
    return true;
  }
  if (IsLocalToken(setting)) {
    return GetLocal(setting, out);
  }
  const SettingId id = schema::IdForToken(setting);
  if (id == SettingId::kUnknown) {
    return false;
  }
  return WireFromModelValue(CurrentValue(id), out);
}

void ServiceSink::SeedLocal(std::string token, WireValue value) {
  local_[std::move(token)] = std::move(value);
}

void ServiceSink::SeedMenuVisibility(std::vector<std::string> hidden, bool refresh_visible) {
  Value selection;
  selection.kind = ValueKind::kList;
  selection.list = std::move(hidden);
  // Preserve the legacy refresh bit until the refresh preference itself is edited. Editing
  // another shortcut must not accidentally reveal a refresh entry hidden by an older config.
  menu_baseline_[SettingId::kHiddenMainMenu] = std::move(selection);
  Value refresh;
  refresh.kind = ValueKind::kBool;
  refresh.boolean = refresh_visible;
  menu_baseline_[SettingId::kRefreshMusicLibrary] = refresh;
}

bool ServiceSink::GetLocal(const std::string_view token, WireValue* out) const {
  const auto staged = staged_local_.find(std::string(token));
  if (staged != staged_local_.end()) {
    if (out != nullptr) {
      *out = staged->second;
    }
    return true;
  }
  const auto found = local_.find(std::string(token));
  if (found == local_.end()) {
    return false;
  }
  if (out != nullptr) {
    *out = found->second;
  }
  return true;
}

bool ServiceSink::GetSavedLocal(const std::string_view token, WireValue* out) const {
  const auto found = local_.find(std::string(token));
  if (found == local_.end()) return false;
  if (out != nullptr) *out = found->second;
  return true;
}

void ServiceSink::Reset() {
  linked_plan_.reset();
  pending_face_inversion_.reset();
  if (service_ && txn_) service_->Cancel(txn_);
  edit_failed_ = false;
  commit_ok_ = true;
  restart_ok_ = true;
  last_commit_failure_ = CommitFailure::kNone;
  local_.clear();
  staged_local_.clear();
  staged_.clear();
  staged_base_.clear();
  staged_token_.clear();
  handled_.clear();
  last_commit_changes_.clear();
  txn_ = 0;
  restart_requested_ = false;
  restart_request_id_ = 0;
  last_commit_durable_ = false;
  saved_revision_ = 0;
  last_commit_requires_restart_ = false;
  restore_profile_.clear();
  restore_defaults_staged_ = false;
  last_commit_restored_defaults_ = false;
  restart_pending_ = false;
  restore_restart_pending_ = false;
  last_commit_status_ = CommitStatus::kNoChanges;
  input_staged_ = false;
  display_preview_requested_.clear();
  display_keep_ok_ = false;
  unhide_songs_ok_ = false;
}

}  // namespace rb_blitz::settings
