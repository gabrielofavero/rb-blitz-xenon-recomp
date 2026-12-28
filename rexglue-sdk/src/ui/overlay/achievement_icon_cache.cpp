#include "ui/overlay/achievement_icon_cache.h"

#include "ui/overlay/image_decode.h"

namespace rex::ui {

AchievementIconCache::AchievementIconCache(IAchievementRegistry* achievements)
    : achievements_(achievements) {}

const ImageTexture* AchievementIconCache::GetIcon(const Achievement& achievement) {
  if (achievement.image_id == 0) {
    return nullptr;
  }
  auto it = cache_.find(achievement.image_id);
  if (it != cache_.end()) {
    return it->second.get();
  }
  return cache_.emplace(achievement.image_id, LoadTexture(achievement.image_id)).first->second.get();
}

std::unique_ptr<ImageTexture> AchievementIconCache::LoadTexture(u32 image_id) {
  if (!achievements_) {
    return nullptr;
  }
  auto bytes = achievements_->GetAchievementIcon(image_id);
  if (!bytes || bytes->empty()) {
    return nullptr;
  }
  int width = 0;
  int height = 0;
  const auto rgba =
      DecodeImageRGBA(reinterpret_cast<const u8*>(bytes->data()), bytes->size(), width, height);
  if (rgba.empty() || width <= 0 || height <= 0) {
    return nullptr;
  }
  auto texture = ImageTexture::Create(width, height, rgba);
  return texture ? std::move(*texture) : nullptr;
}

}  // namespace rex::ui
