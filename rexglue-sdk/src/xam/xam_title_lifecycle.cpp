#include "xam/xam_title_lifecycle.h"

#include "xam/socket_object.h"
#include "xam/enumerator_object.h"
#include <rex/kernel/object/object_table.h>
#include "xam/xam_state.h"
#include <rex/filesystem/xdbf.h>
#include <rex/xam/content_manager.h>
#include <rex/xam/achievement_manager.h>
#include <rex/xam/title_lifecycle.h>

namespace rex::xam {

XAMTitleLifecycle::XAMTitleLifecycle() = default;

XAMTitleLifecycle::~XAMTitleLifecycle() = default;

Result<void> XAMTitleLifecycle::AttachTitle(const XAMKernelInterfaces& title) {
  state_ = std::make_unique<XAMState>(title);
  return {};
}

void XAMTitleLifecycle::AttachSystems(rex::ui::IUISystem* ui, rex::hid::IInputSystem* input,
                                      const VideoMode& video_mode) {
  state_->AttachInput(input);
  state_->SetVideoMode(video_mode);
  state_->SetUI(ui);
}

void XAMTitleLifecycle::SetTitleLanguage(rex::kernel::XLanguage language) {
  state_->SetUserLanguage(language);
}

void XAMTitleLifecycle::DetachSystems() {
  if (state_) {
    state_->DetachInput();
    state_->SetUI(nullptr);
  }
}

void XAMTitleLifecycle::ShutdownSockets() {
  if (state_) {
    ::rex::xam::ShutdownSockets(state_->GetTitle().objects);
  }
}

void XAMTitleLifecycle::DestroyApps() {
  if (state_) {
    state_->ReleaseApps();
  }
}

void XAMTitleLifecycle::DetachTitle() {
  state_.reset();
}

IContentManager& XAMTitleLifecycle::GetContentManager() {
  return state_->GetContentManager();
}

IAchievementManager& XAMTitleLifecycle::GetAchievementManager() {
  return state_->GetAchievementManager();
}

Result<u64> XAMTitleLifecycle::GetUserXUID() const {
  if (!state_) return Err<u64>(ErrorCategory::kNotFound,"no title profile is attached");
  return Ok<u64>(state_->GetUserProfile().GetXUID());
}

Result<u64> XAMTitleLifecycle::GetAggregateItemCount(u32 handle) const {
  if (!state_) return Err<u64>(ErrorCategory::kNotFound, "no title is attached");
  auto enumerator = state_->GetTitle().objects.Get<EnumeratorObject>(handle);
  if (!enumerator || !enumerator->aggregate_item_count) {
    return Err<u64>(ErrorCategory::kNotFound, "no aggregate enumeration exists for the handle");
  }
  return Ok(u64(*enumerator->aggregate_item_count));
}

Result<void> XAMTitleLifecycle::ReplaceContentSources(ContentSources sources) {
  if (!state_) return Err(ErrorCategory::kNotFound, "no title content manager is attached");
  return state_->GetContentManager().ReplaceContentSources(std::move(sources));
}

Result<void> XAMTitleLifecycle::SetContentValidator(filesystem::MountValidator validator) {
  if (!state_) return Err(ErrorCategory::kNotFound, "no title content manager is attached");
  state_->GetContentManager().SetContentValidator(std::move(validator));
  return Ok();
}

u32 XAMTitleLifecycle::GetTitleID() const {
  return state_->GetTitleID();
}

std::unique_ptr<filesystem::IXDBFTitleData> XAMTitleLifecycle::GetTitleXDBF() const {
  return state_->OpenTitleXDBF();
}

}  // namespace rex::xam
