// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <cstdint>
#include <array>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "loading/overdrive_icon.h"

namespace rb_blitz::ui::input_font {

inline constexpr char kResultsSharedRecord[] = "ui/results_hub/gen/results_shared.milo_xbox";
inline constexpr char kResultsBreakdownRecord[] = "ui/results_hub/gen/results_breakdown.milo_xbox";
inline constexpr char kCareerResultsRecord[] = "ui/results_hub/gen/career_results.milo_xbox";
inline constexpr char kCareerStatRecord[] = "ui/results_hub/gen/career_stat.milo_xbox";

bool PreparePortraitResultsShared(const std::vector<uint8_t>& source,
                                  const std::vector<uint8_t>& buttons, float aspect,
                                  std::vector<uint8_t>* scene, std::string* error,
                                  bool mobile_window_orientation = false);
bool PreparePortraitResultsBreakdown(const std::vector<uint8_t>& source,
                                     const std::vector<uint8_t>& career,
                                     const std::vector<uint8_t>& stats,
                                     const std::vector<uint8_t>& buttons, float aspect,
                                     std::vector<uint8_t>* scene, std::string* error);
// Bind detached panel content to the directory fitted by the viewport draw hook.
bool PreparePortraitCanvas(const std::vector<uint8_t>& source,
                           std::vector<uint8_t>* scene, std::string* error,
                           bool keep_detached_footer = false);

// Derive an icon-only copy of the installed Pentatonic font scene. Its glyph
// table is private; the texture still shares the retail 1024-square identity.
// No game art is stored in the project.
bool PrepareScene(const std::vector<uint8_t>& source, std::vector<uint8_t>* scene,
                  std::vector<uint8_t>* original_bc3, std::string* error);
// Read the retail button sheet from the installed game scene before any font
// draw. Some screens use only the private font and never upload buttons.tex.
bool PrepareOriginalButtons(const std::vector<uint8_t>& source, std::string* error);
// Cache the four original PS pad mip chains from the installed Xbox 360 scene.
// Used only in memory when a layout selects retail_pad_family = "ps".
using RetailPsPads = std::array<std::vector<std::vector<uint8_t>>, 4>;
bool PrepareRetailPsPads(const std::vector<uint8_t>& source, std::string* error);
std::shared_ptr<const RetailPsPads> OriginalPsPadsBc3();
inline constexpr char kControllerSceneRecord[] =
    "ui/controller_config/gen/controller_config.milo_xbox";
// A second private font aliases early, proven glyph codes to the reserved
// footer image tiles without changing P9 mapping-row glyphs.
bool PrepareHintScene(const std::vector<uint8_t>& icon_scene, std::vector<uint8_t>* scene,
                      std::string* error);
bool PrepareList(const std::vector<uint8_t>& source, std::vector<uint8_t>* scene,
                 std::string* error);
bool PrepareInlineHelp(const std::vector<uint8_t>& source, std::vector<uint8_t>* scene,
                       std::string* error);
// Point the loading begin prompt, rotating tip and Power-up descriptions at
// the action-hint font, leaving unrelated label styles on their retail fonts.
bool PrepareLoading(const std::vector<uint8_t>& source, std::vector<uint8_t>* scene,
                    std::string* error);
bool RetargetLoadingInitialTip(const std::vector<uint8_t>& source, std::string_view from,
                               std::string_view to, std::vector<uint8_t>* scene,
                               std::string* error);
// Fit the native song-loading tip, power-up row and status to portrait.
bool PreparePortraitSongLoading(const std::vector<uint8_t>& source, float aspect,
                                std::vector<uint8_t>* scene, std::string* error);
// Point the splash start label at the action-hint font.
bool PrepareSplash(const std::vector<uint8_t>& source, std::vector<uint8_t>* scene,
                   std::string* error);
// Text-only native Start prompt and a soft vignette around the authored backdrop.
bool PreparePortraitSplash(const std::vector<uint8_t>& source,
                           const std::vector<uint8_t>& button_source, float aspect,
                           std::vector<uint8_t>* scene, std::string* error,
                           bool mobile_window_orientation = false);
// Zoom the Ultimate bitmap in its distinct startup scene without changing its aspect.
bool PreparePortraitStartupLogo(const std::vector<uint8_t>& source,
                               std::vector<uint8_t>* scene, std::string* error);
// Reflow the native autosave warning for height-filling portrait presentation.
bool PreparePortraitAutosave(const std::vector<uint8_t>& source, float aspect,
                            std::vector<uint8_t>* scene, std::string* error);
inline constexpr char kAutosaveRecord[] = "ui/startup/gen/autosave_warning.milo_xbox";
// Fit the shared confirmation scene with full-width buttons and independent text wrapping.
bool PreparePortraitPrompt(const std::vector<uint8_t>& source, float aspect,
                           std::vector<uint8_t>* scene, std::string* error);
bool PreparePortraitPromptList(const std::vector<uint8_t>& source,
                               const std::vector<uint8_t>& button_source,
                               std::vector<uint8_t>* scene, std::string* error);
inline constexpr char kPortraitPromptListRecord[] =
    "ui/resource/lists/gen/portrait_prompt.milo_xbox";
// Preserve the native pause providers, routes and animation with touch-sized rows.
bool PreparePortraitPause(const std::vector<uint8_t>& source,
                          const std::vector<uint8_t>& button_source, float aspect,
                          std::vector<uint8_t>* scene, std::string* error);
inline constexpr char kPauseRecord[] = "ui/pause/gen/pause.milo_xbox";
inline constexpr char kMobilePauseRecord[] = "ui/pause/gen/pause_mobile.milo_xbox";
inline constexpr char kMobilePauseConfirmationRecord[] = "ui/pause/gen/confirmation_message_mobile.milo_xbox";
bool PrepareMobilePause(const std::vector<uint8_t>& source,
                        const std::vector<uint8_t>& button_source, float aspect,
                        std::vector<uint8_t>* scene, std::string* error);
// Crop the settings backdrop, fit its native list/title and retain one Back
// action above a native button mesh. Both menu and pause settings use this copy.
bool PreparePortraitSettings(const std::vector<uint8_t>& source,
                             const std::vector<uint8_t>& button_source, float aspect,
                             std::vector<uint8_t>* scene, std::string* error,
                             std::string_view title_token = {});
struct MobileScenePose {
  std::array<float, 3> position, scale;
  bool operator==(const MobileScenePose&) const = default;
};
struct MobileSceneText {
  float width, height, size;
  uint32_t alignment, fit;
  bool operator==(const MobileSceneText&) const = default;
};
struct MobileSceneObjectLayout {
  // An empty name sets the owning panel directory's local position.
  std::string name;
  std::optional<MobileScenePose> wide_pose, portrait_pose;
  std::optional<MobileSceneText> wide_text, portrait_text;
  std::string wide_list, portrait_list;
  int wide_rows = 0, portrait_rows = 0;
  std::optional<float> wide_scroll_time, portrait_scroll_time;
  std::optional<bool> wide_showing, portrait_showing;
};
using MobileSceneLayout = std::vector<MobileSceneObjectLayout>;
// Keep the landscape scene and its native widgets. Derive both sets of live
// component values from the two verified scene records and include the
// portrait footer's native surfaces in their shared directory.
bool PrepareMobileScene(const std::vector<uint8_t>& wide, const std::vector<uint8_t>& portrait,
                        std::vector<uint8_t>* scene, MobileSceneLayout* layout, std::string* error);
bool PrepareAudioScene(const std::vector<uint8_t>& source,
                       const std::vector<uint8_t>& button_source, float aspect, bool portrait,
                       std::vector<uint8_t>* scene, std::string* error);
bool PrepareRenderScaleScene(const std::vector<uint8_t>& audio_scene, float aspect,
                             bool portrait, bool four_stop_wheel,
                             std::vector<uint8_t>* scene, std::string* error);
inline constexpr char kFourStopWheelSource[] = "ui/resource/sliders/gen/slider_options.milo_xbox";
inline constexpr char kFourStopWheelRecord[] = "ui/resource/sliders/gen/slider_scale_four.milo_xbox";
bool PrepareFourStopWheel(const std::vector<uint8_t>& source,
                          std::vector<uint8_t>* scene, std::string* error);
bool PreparePortraitCredits(const std::vector<uint8_t>& source,
                           const std::vector<uint8_t>& button_source, float aspect,
                           std::vector<uint8_t>* scene, std::string* error);
bool PreparePortraitCreditsList(const std::vector<uint8_t>& source, float aspect,
                               std::vector<uint8_t>* scene, std::string* error);
// Fit the native calibration steps and controller diagrams to the portrait surface.
bool PreparePortraitControls(const std::vector<uint8_t>& source,
                             const std::vector<uint8_t>& button_source,
                             const std::vector<uint8_t>& welcome_source, float aspect,
                             std::vector<uint8_t>* scene, std::string* error);
bool PreparePortraitActions(const std::vector<uint8_t>& source, float aspect,
                            std::vector<uint8_t>* scene, std::string* error);
inline constexpr char kPortraitActionsRecord[] = "ui/resource/inline_help/gen/portrait_actions.milo_xbox";
// Native bottom action buttons shared by connection prompts and graphics loading.
bool PreparePortraitConnection(const std::vector<uint8_t>& source,
                               const std::vector<uint8_t>& button_source, float aspect,
                               std::vector<uint8_t>* scene, std::string* error,
                               bool mobile_window_orientation = false);
inline constexpr float kMobileConnectionSurfaceWidth = 100;
// Private unlit copy of the regular font used by Help & Options.
bool PreparePortraitSplashFont(const std::vector<uint8_t>& source,
                              std::vector<uint8_t>* scene, std::string* error);
// Derive persistent native buttons and a selection cell for the six portrait rows.
bool PreparePortraitSplashList(const std::vector<uint8_t>& source,
                               const std::vector<uint8_t>& button_source, std::vector<uint8_t>* scene,
                               std::string* error, bool input_icons = false);
bool PreparePortraitCalibrationList(const std::vector<uint8_t>& source,
                                    const std::vector<uint8_t>& button_source,
                                    std::vector<uint8_t>* scene, std::string* error);
inline constexpr char kPortraitCalibrationListRecord[] =
    "ui/resource/lists/gen/portrait_calibration.milo_xbox";
inline constexpr char kSplashListRecord[] = "ui/resource/lists/gen/list_splash.milo_xbox";
inline constexpr char kMobilePortraitSplashListRecord[] =
    "ui/resource/lists/gen/list_mobile_splash_portrait.milo_xbox";
inline constexpr char kMobileLandscapeSplashListRecord[] =
    "ui/resource/lists/gen/list_mobile_splash_landscape.milo_xbox";
inline constexpr char kPortraitSplashFontRecord[] = "ui/resource/fonts/gen/portrait_splash.milo_xbox";
// Give the song-list sort label the live Interface Sort icon font.
bool PrepareSongSelect(const std::vector<uint8_t>& source, std::vector<uint8_t>* scene,
                       std::string* error);
// Reflow the installed song panel, keeping its provider, artwork and modal list.
bool PreparePortraitSongs(const std::vector<uint8_t>& source,
                          const std::vector<uint8_t>& button_source, float aspect,
                          std::vector<uint8_t>* scene, std::string* error);
struct MobileSceneGroups {
  std::vector<std::string> landscape;
  std::vector<std::string> portrait;
};
using MobileSongSceneGroups = MobileSceneGroups;
bool PrepareMobileSongs(const std::vector<uint8_t>& source,
                        const std::vector<uint8_t>& button_source, float aspect,
                        std::vector<uint8_t>* scene, MobileSongSceneGroups* groups,
                        std::string* error);
bool PrepareMobilePowerups(const std::vector<uint8_t>& source,
                           const std::vector<uint8_t>& button_source, float aspect,
                           std::vector<uint8_t>* scene, MobileSceneGroups* groups,
                           std::string* error);
// Reflow RhythmVerse's native catalogue, offer and shared detail scenes.
bool PreparePortraitStore(const std::vector<uint8_t>& source,
                          const std::vector<uint8_t>& button_source, std::string_view kind,
                          float aspect, std::vector<uint8_t>* scene, std::string* error);
bool PreparePortraitStoreList(const std::vector<uint8_t>& source,
                              const std::vector<uint8_t>& button_source, std::string_view kind,
                              std::vector<uint8_t>* scene, std::string* error);
bool PrepareMobileStore(const std::vector<uint8_t>& source,
                        const std::vector<uint8_t>& button_source, std::string_view kind,
                        float aspect, std::vector<uint8_t>* scene, MobileSceneGroups* groups,
                        std::string* error);
inline constexpr char kPortraitStoreDialogRecord[] = "ui/error/gen/portrait_store_dialog.milo_xbox";
inline constexpr char kMobileStoreDialogRecord[] = "ui/error/gen/mobile_store_dialog.milo_xbox";
// Native message rows retain their provider-selected icons beside the subject.
bool PreparePortraitMessages(const std::vector<uint8_t>& source,
                             const std::vector<uint8_t>& button_source, float aspect,
                             std::vector<uint8_t>* scene, std::string* error);
bool PreparePortraitMessagesList(const std::vector<uint8_t>& source,
                                 const std::vector<uint8_t>& button_source, float aspect,
                                 std::vector<uint8_t>* scene, std::string* error);
bool PrepareMobileMessages(const std::vector<uint8_t>& source,
                           const std::vector<uint8_t>& button_source, float aspect,
                           std::vector<uint8_t>* scene, MobileSceneGroups* groups, std::string* error);
inline constexpr char kMessagesRecord[] = "ui/inbox/gen/inbox.milo_xbox";
inline constexpr char kPortraitMessagesListRecord[] = "ui/resource/lists/gen/portrait_inbox.milo_xbox";
bool PreparePortraitRecommendations(const std::vector<uint8_t>& source,
                                    const std::vector<uint8_t>& button_source,
                                    const std::vector<uint8_t>& background_source, float aspect,
                                    std::vector<uint8_t>* scene, std::string* error);
bool PrepareMobileRecommendations(const std::vector<uint8_t>& source,
                                  const std::vector<uint8_t>& button_source,
                                  const std::vector<uint8_t>& background_source, float aspect,
                                  std::vector<uint8_t>* scene, MobileSceneGroups* groups,
                                  std::string* error);
// Preserve the native album widget/material callback and compact leaderboard fields.
bool PreparePortraitRecommendationList(const std::vector<uint8_t>& source, float aspect,
                                       std::vector<uint8_t>* scene, std::string* error);
bool PreparePortraitRecommendationLeaderboard(const std::vector<uint8_t>& source, float aspect,
                                              std::vector<uint8_t>* scene, std::string* error);
inline constexpr char kRecommendationsRecord[] = "ui/recommendations/gen/recommendations.milo_xbox";
inline constexpr char kPortraitRecommendationListRecord[] = "ui/resource/lists/gen/portrait_recommendations.milo_xbox";
inline constexpr char kPortraitRecommendationLeaderboardRecord[] = "ui/resource/lists/gen/portrait_rec_leaders.milo_xbox";
inline constexpr char kCareerLeaderboardRecord[] = "ui/song_leaderboard/gen/career_leaderboard.milo_xbox";
bool PreparePortraitCareerLeaderboard(const std::vector<uint8_t>& source,
                                     const std::vector<uint8_t>& button_source,
                                     const std::vector<uint8_t>& background_source, float aspect,
                                     std::vector<uint8_t>* scene, std::string* error);
bool PreparePortraitPowerups(const std::vector<uint8_t>& source,
                            const std::vector<uint8_t>& button_source, float aspect,
                            std::vector<uint8_t>* scene, std::string* error);
bool PreparePortraitPowerupList(const std::vector<uint8_t>& source, bool categories,
                               std::vector<uint8_t>* scene, std::string* error);
inline constexpr char kPortraitPowerupCategoriesRecord[] =
    "ui/resource/lists/gen/portrait_powerup_categories.milo_xbox";
inline constexpr char kPortraitPowerupChoicesRecord[] =
    "ui/resource/lists/gen/portrait_powerup_choices.milo_xbox";
bool PreparePortraitSongList(const std::vector<uint8_t>& source,
                             const std::vector<uint8_t>& button_source, bool grouped,
                             std::vector<uint8_t>* scene, std::string* error);
inline constexpr char kPortraitSongListRecord[] = "ui/resource/lists/gen/portrait_mysongs.milo_xbox";
inline constexpr char kPortraitSongSearchRecord[] = "ui/resource/lists/gen/portrait_song_search.milo_xbox";
// Center the resting speaker artwork on the calibration countdown's axis.
bool PrepareCalibrationLayout(const std::vector<uint8_t>& source, std::vector<uint8_t>* scene,
                              std::string* error);
bool PrepareCalibrationFadeScene(const std::vector<uint8_t>& source, std::vector<uint8_t>* scene,
                                 std::string* error);
bool PrepareCalibration(const std::vector<uint8_t>& source, std::vector<uint8_t>* scene,
                        std::string* error);
// The four calibration button textures, in Xbox released/pressed, PS3
// released/pressed order. Read from the installed scene; never packaged.
using CalibrationButtons = std::array<std::vector<std::vector<uint8_t>>, 4>;
std::shared_ptr<const CalibrationButtons> OriginalCalibrationButtons();
bool PrepareHudHints(const std::vector<uint8_t>& source, std::vector<uint8_t>* scene,
                     std::string* error);
// Author native touch controls before replacing hint fonts.
bool PrepareTouchGameplayHud(const std::vector<uint8_t>& source,
                             std::vector<uint8_t>* scene, std::string* error);
bool PrepareTutorialDialog(const std::vector<uint8_t>& source,
                           const std::vector<uint8_t>& button_source,
                           std::vector<uint8_t>* scene, std::string* error);
bool PreparePowerupSelect(const std::vector<uint8_t>& source, std::vector<uint8_t>* scene,
                          std::string* error);
bool PrepareErrorReturn(const std::vector<uint8_t>& source, std::vector<uint8_t>* scene,
                        std::string* error);
bool PrepareAccountLink(const std::vector<uint8_t>& source, std::vector<uint8_t>* scene,
                        std::string* error);
std::shared_ptr<const std::vector<uint8_t>> OriginalBc3();
std::shared_ptr<const std::vector<uint8_t>> PrivateBc3();
std::shared_ptr<const std::vector<uint8_t>> OriginalButtonsBc3();

inline constexpr char kSceneRecord[] = "ui/resource/fonts/gen/pentatonic.milo_xbox";
inline constexpr char kButtonSceneRecord[] = "ui/resource/fonts/gen/buttons.milo_xbox";
inline constexpr char kIconSceneRecord[] = "ui/resource/fonts/gen/input_icons.milo_xbox";
inline constexpr char kHintSceneRecord[] = "ui/resource/fonts/gen/inline_help_icons.milo_xbox";
inline constexpr char kListRecord[] = "ui/resource/lists/gen/list_options_main.milo_xbox";
inline constexpr char kInlineHelpRecord[] = "ui/resource/inline_help/gen/default.milo_xbox";
inline constexpr char kLoadingRecord[] = "ui/loading/gen/loading.milo_xbox";
inline constexpr char kConnectionRecord[] = "ui/net/gen/server_connect.milo_xbox";
inline constexpr char kSplashRecord[] = "ui/splash/gen/splash.milo_xbox";
inline constexpr char kSongSelectRecord[] = "ui/song_select/gen/song_select.milo_xbox";
inline constexpr char kSongListRecord[] = "ui/resource/lists/gen/list_mysongs.milo_xbox";
bool PrepareSongRailPreview(const std::vector<uint8_t>& source, const std::vector<uint8_t>& buttons,
                            const std::vector<uint8_t>& song_list,
                            std::vector<uint8_t>* scene, std::string* error);
bool PrepareSongManagement(const std::vector<uint8_t>& source,
                           const std::vector<uint8_t>& button_source,
                           std::vector<uint8_t>* scene, std::string* error);
bool PreparePortraitSongManagement(const std::vector<uint8_t>& source,
                                   const std::vector<uint8_t>& button_source, float aspect,
                                   std::vector<uint8_t>* scene, std::string* error);
bool PrepareDownloadQueue(const std::vector<uint8_t>& popup,
                          const std::vector<uint8_t>& store_info,
                          const std::vector<uint8_t>& buttons, bool portrait, float aspect,
                          std::vector<uint8_t>* scene, std::string* error);
bool PrepareMobileDownloadQueue(const std::vector<uint8_t>& popup,
                                const std::vector<uint8_t>& store_info,
                                const std::vector<uint8_t>& buttons, float aspect,
                                std::vector<uint8_t>* scene, MobileSceneGroups* groups,
                                std::string* error);
inline constexpr std::string_view kMobileQueuePortraitPrefix = "rbbz_portrait_";
bool PrepareDownloadQueueList(const std::vector<uint8_t>& source, bool portrait,
                              std::vector<uint8_t>* scene, std::string* error);
bool PrepareSongManagementCard(const std::vector<uint8_t>& source,
                               const std::vector<uint8_t>& album_source,
                               std::vector<uint8_t>* scene, std::string* error,
                               const std::vector<uint8_t>* portrait_buttons = nullptr,
                               float aspect = 0);
inline constexpr char kCalibrationRecord[] = "ui/calibration/gen/cal_auto.milo_xbox";
inline constexpr char kHudRecord[] = "track/gen/hud.milo_xbox";
inline constexpr char kPowerupSelectRecord[] = "ui/powerup_select/gen/powerup_select.milo_xbox";
inline constexpr char kErrorReturnRecord[] = "ui/error/gen/error_general.milo_xbox";
inline constexpr char kAccountLinkRecord[] = "ui/rbworld_link/gen/rbworld_link.milo_xbox";
inline constexpr uint32_t kRetailAtlasSize = 1024;
inline constexpr uint32_t kAtlasSize = 1024;
static_assert(kAtlasSize == kRetailAtlasSize);
inline constexpr uint32_t kIconFirst = 0x80;
inline constexpr uint32_t kIconCount = 180;
inline constexpr uint32_t kHintCount = 16;
// Image slots 101..116 belong to action hints. The hint font aliases early
// private glyph codes to these tiles, leaving P9's row glyphs unchanged.
inline constexpr uint32_t kHintFirst = 101;
// The first reserved tile is free in the font. Previous uses a separate button
// sheet, and the splash's 0x80 glyph samples the dedicated Start tile.
inline constexpr uint32_t kCalibrationTapIcon = kHintFirst;
inline constexpr uint32_t kCalibrationTapGlyphCode = 0x90;
inline constexpr uint32_t kSplashStartHint = 15;
inline constexpr uint32_t kSplashGlyphCode = 0x80;
inline constexpr uint32_t kInterfaceStartHint = 4;
// The loading screen's rotating power-up tip is a gameplay action, unlike its
// begin-song prompt and the footer actions. It uses an unused hint tile.
inline constexpr uint32_t kGameplayPowerupHint = 6;
inline constexpr uint32_t kGameplayFirstNoteHint = 7;
inline constexpr uint32_t kGameplaySecondNoteHint = 8;
inline constexpr uint32_t kGameplayMoveRightHint = 9;
inline constexpr uint32_t kGameplayMoveLeftHint = 10;
inline constexpr uint32_t kGameplayPauseHint = 12;
inline constexpr uint32_t kRowIconCount = kIconCount - kHintCount;
inline constexpr uint32_t RowGlyphIndex(uint32_t index) {
  return index < kHintFirst ? index : index + kHintCount;
}
inline constexpr uint32_t kIconSize = 32;
inline constexpr uint32_t kIconColumns = 28;
inline constexpr uint32_t kIconColumnStride = 36;
inline constexpr uint32_t kIconInsetX = 2;
inline constexpr uint32_t kIconRowStride = 36;
inline constexpr uint32_t kIconInsetY = 2;
// RndFont samples the cell height; the final glyph float is advance, not height.
inline constexpr float kOriginalFontCellWidth = 84.25f;
inline constexpr float kOriginalFontCellHeight = 79.5f;
inline constexpr float kFontCellWidth = 36.0f;
inline constexpr float kFontCellHeight = 36.0f;
inline constexpr uint32_t kIconTop = 768;
inline constexpr uint32_t kMipCount = 7;
inline constexpr uint32_t kPrivateIconSize = 64;
inline constexpr uint32_t kPrivateCellSize = 68;
inline constexpr uint32_t kPrivateColumns = 15;
inline constexpr uint32_t kPrivateInset = 2;
inline constexpr uint32_t kLoadingOverdriveFirstTile = kIconCount;
inline constexpr uint32_t kAtlasIconCount = kLoadingOverdriveFirstTile + loading::kOverdriveIcons.size();
inline constexpr uint32_t kLoadingOverdriveArtSize = 32;
inline constexpr uint32_t kLoadingOverdriveWidth = 38;
inline constexpr uint32_t kLoadingOverdriveArtTop = 7;
inline constexpr float kPrivateFontCellWidth = 68.0f;
inline constexpr float kPrivateFontCellHeight = 68.0f;
inline constexpr uint32_t PrivateIconX(uint32_t index) {
  return (index % kPrivateColumns) * kPrivateCellSize + kPrivateInset;
}
inline constexpr uint32_t PrivateIconY(uint32_t index) {
  return (index / kPrivateColumns) * kPrivateCellSize + kPrivateInset;
}
static_assert(kPrivateColumns * kPrivateCellSize <= kAtlasSize);
static_assert(((kAtlasIconCount + kPrivateColumns - 1) / kPrivateColumns) * kPrivateCellSize <=
              kAtlasSize);
inline constexpr uint32_t IconSize(uint32_t) { return kIconSize; }
inline constexpr uint32_t IconX(uint32_t index) {
  return (index % kIconColumns) * kIconColumnStride + kIconInsetX;
}
inline constexpr uint32_t IconY(uint32_t index) {
  return kIconTop + (index / kIconColumns) * kIconRowStride + kIconInsetY;
}
static_assert(kIconColumns * kIconColumnStride <= kAtlasSize);
static_assert(kIconTop + ((kIconCount + kIconColumns - 1) / kIconColumns) * kIconRowStride <=
              kAtlasSize);
inline constexpr uint32_t GlyphCode(uint32_t index) {
  // Keep the accepted first 45 codes stable. The private icon font may also use
  // occupied retail glyph records because ordinary labels use the original font.
  constexpr uint32_t extra[] = {
      0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA8, 0xAF, 0xB1,
      0xB2, 0xB3, 0xB4, 0xB5, 0xB6, 0xB7, 0xB8};
  if (index < 30) {
    uint32_t code = kIconFirst + index;
    if (code >= 0x8A) ++code;
    if (code >= 0x9A) ++code;
    return code;
  }
  if (index < 45) return extra[index - 30];
  uint32_t remaining = index - 45;
  for (uint32_t code = 0xB9; code < 0x100; ++code) {
    if (remaining-- == 0) return code;
  }
  constexpr char ascii[] =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789!?";
  for (uint32_t i = 0; i < sizeof(ascii) - 1; ++i) {
    if (remaining-- == 0) return ascii[i];
  }
  return 0;
}
static_assert(GlyphCode(kGameplayPowerupHint) == 0x86);
static_assert(GlyphCode(kInterfaceStartHint) == 0x84);
static_assert(kSplashGlyphCode == 0x80);
static_assert(GlyphCode(kGameplayMoveLeftHint) == 0x8B);
static_assert(GlyphCode(kGameplayPauseHint) == 0x8D);

}  // namespace rb_blitz::ui::input_font
