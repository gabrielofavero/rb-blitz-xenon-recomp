// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <string_view>

#include "ui/portrait_viewport.h"

namespace rb_blitz::ui {

inline constexpr std::array<float, 4> kMenuButtonNormal{.063f, .051f, .11f, .67f};
inline constexpr std::array<float, 4> kMenuButtonBorder{.90f, .85f, .95f, .19f};
inline constexpr std::array<float, 4> kMenuButtonHover{1, .855f, .086f, 1};
inline constexpr float kFooterOpacity = .8f;
// Midpoint of the marquee's two rows of lights in the guest scene.
inline constexpr float kPortraitTitleCenter = 164.6512f;
// Hub marquee rails settle at 204.37975 and 169.79509 in the background panel.
inline constexpr float kPortraitHubTitleCenter = (204.37975f + 169.79509f) / 2;
inline constexpr float kPortraitCalibrationInstructionsZ = 116;
inline constexpr float kPortraitCalibrationInstructionsHeight = 58;
inline constexpr float kPortraitCalibrationSpeakerZ = -16;
inline constexpr float kPortraitCalibrationPromptZ = 49;
inline constexpr float kPortraitCalibrationMeterZ = -34;
inline constexpr float kPortraitCalibrationProgressZ = -96;
inline constexpr float kPortraitCalibrationHitCountZ = -121;
inline constexpr float kPortraitCalibrationStatusZ = -144;
inline constexpr float kPortraitCalibrationOffsetZ = -167;
inline constexpr std::array<const char*, 6> kPortraitCalibrationGraphics{
    "cal_metronome.grp", "cal_bg.grp", "visuals_anim.grp", "audio_anim.grp",
    "prog_bar.grp", "cal_reps.lbl"};
// Conservative bounds across the native logo meshes and their animation keys.
inline constexpr float kPortraitLogoTop = 206.f;
inline constexpr float kPortraitLogoBottom = -176.f;
inline constexpr float kPortraitLogoWidth = 499.4504f;
inline constexpr float kPortraitStatusTextBottomZ = -150.f;

inline std::array<float, 4> FooterButtonColor(bool border, bool hovered = false) {
  auto color = border ? kMenuButtonBorder : hovered ? kMenuButtonHover : kMenuButtonNormal;
  color[3] *= kFooterOpacity;
  return color;
}

inline std::array<float, 4> LoadingButtonColor(bool border, bool hovered = false) {
  // A light plum tint lets the warm backdrop show through without a yellow highlight.
  return border ? std::array<float, 4>{.90f, .85f, .95f, .09f} :
      std::array<float, 4>{.72f, .66f, .79f, hovered ? .28f : .18f};
}

struct PortraitSplashLayout {
  float width;
  float logo_scale, logo_x, logo_z;
  float title_logo_z;
  float start_scale, start_z;
  // The label in start.but is the template for the song-loading prompt.
  static constexpr float start_text_size = 28.63057f, start_text_width = 335, start_text_height = 50;
  static constexpr float start_glyph_size = 33.40233f;
  float list_scale, menu_list_scale, list_z;
  float city_scale, city_z;
};

inline constexpr float kPortraitMenuButtonWidth = 364.5f;
inline constexpr float kPortraitMenuRowStep = 62.f;

// Title/loading and menu poses in the guest UI camera's 480-unit height.
// Bounds measured from the installed animated logo's thirteen mesh records.
inline PortraitSplashLayout PortraitSplash(float aspect, bool mobile_title = false) {
  if (!std::isfinite(aspect) || aspect <= 0) aspect = 9.f / 16.f;
  const float width = 480 * std::clamp(aspect, .3f, .9f);
  // Center the symmetric wordmark, rather than its asymmetric decorations.
  constexpr float logo_z = 15.408f;
  const float list_scale = std::min(width * .76f / kPortraitMenuButtonWidth, .55f);
  // Like the reference's cqw units, top spacing follows visible width.
  const float flow_width = std::min(width, 270.f);
  // Preserve the title's existing size and pose across all splash states.
  const float list_top = 240 - flow_width * .8f + 26.375f * list_scale;
  const float logo_scale = std::min(.95f * std::min(width * (mobile_title ? .98f : .94f) / kPortraitLogoWidth, .68f),
      (236 - list_top - 8) / (kPortraitLogoTop - kPortraitLogoBottom));
  const float title_logo_z = 240 - flow_width * .625f - logo_z * logo_scale;
  const float menu_top = title_logo_z + kPortraitLogoBottom * logo_scale - 8;
  // Fit all six rows below the fixed logo, above the city and footer region.
  const float menu_width_scale = mobile_title ? std::min(width * .79f / kPortraitMenuButtonWidth, .55f)
                                             : list_scale;
  const float menu_list_scale = std::min(menu_width_scale,
      (menu_top + 164) / (5 * kPortraitMenuRowStep + 52.75f));
  const float list_z = menu_top - 26.375f * menu_list_scale;
  const float city_scale = .205f;
  return {width, logo_scale, 0, title_logo_z, title_logo_z,
          .95f * width * .65f / 256, mobile_title ? -162.f : kPortraitStatusTextBottomZ + 10,
          // Crop the solid strip beneath the road and overlap the bottom edge.
          list_scale, menu_list_scale, list_z, city_scale, -248 + 131.94f * city_scale};
}

inline PortraitFit FitMobilePortraitSplash(const PortraitSplashLayout& layout, PortraitViewport viewport) {
  // The backdrop is full bleed. The logo and controls already have insets, so
  // fit only their bounds to the safe area, including the sixth optional row.
  constexpr float rim = 2;
  const float row_bottom = layout.list_z - (5 * kPortraitMenuRowStep + 26.375f) * layout.menu_list_scale;
  const float start_bottom = layout.start_z - layout.start_text_height * layout.start_scale / 2;
  return FitPortraitViewport(layout.width / 480, viewport, PortraitContentBounds{
      std::max({kPortraitLogoWidth * layout.logo_scale, kPortraitMenuButtonWidth * layout.menu_list_scale,
                layout.start_text_width * layout.start_scale}) / 2 + rim,
      layout.logo_z + kPortraitLogoTop * layout.logo_scale + rim,
      std::min(row_bottom, start_bottom) - rim});
}

inline constexpr float kPortraitAutosaveSpinnerScale = .5f;
inline constexpr float kPortraitAutosaveSpinnerRadius = 14.f;
inline constexpr float kPortraitAutosaveGap = 27.f;

struct PortraitPauseLayout {
  static constexpr int rows = 9;  // Includes Quick Restart and the trial upgrade action.
  float width, height, title_size, title_z, list_scale, list_z;
};

inline PortraitPauseLayout PortraitPause(float aspect) {
  const float width = std::min(PortraitSplash(aspect).width * .90f, 246.f);
  const float list_scale = (width - 24) / 367.f;
  const float rows_height = ((PortraitPauseLayout::rows - 1) * kPortraitMenuRowStep + 55.25f) *
                            list_scale;
  const float height = rows_height + 74;
  return {width, height, std::min(22.f, (width - 24) / 7.f), height / 2 - 27,
          list_scale, height / 2 - 59 - 27.625f * list_scale};
}
inline constexpr float kPortraitLibraryContentTop = 148;
inline constexpr float kPortraitLibraryGap = 5;
inline constexpr float kPortraitLibraryInset = 10;
inline constexpr float kPortraitLibraryButtonHeight = 28;
inline constexpr float kPortraitLibraryFooterZ = -203;
inline constexpr float kPortraitLibraryFooterTop = kPortraitLibraryFooterZ + kPortraitLibraryButtonHeight / 2;

inline float PortraitLibraryWidth(float aspect) {
  return PortraitSplash(aspect).width * .92f;
}

struct PortraitCareerLeaderboardLayout {
  float text_width, title_size, notice_size, icon_size;
  static constexpr float title_z = 179, title_height = 64;
  static constexpr float icon_z = 75;
  static constexpr float notice_z = -58, notice_height = 152;
};

inline PortraitCareerLeaderboardLayout PortraitCareerLeaderboard(float aspect) {
  const float width = PortraitSplash(aspect).width * .90f;
  return {width, std::min(19.f, width / 12), std::min(18.f, width / 10.5f),
          std::min(96.f, width * .48f)};
}

inline constexpr float kPortraitSongRowHeight = 55;
inline constexpr float kPortraitSongRowStep = 60;
inline constexpr float kPortraitSongListWidth = 420;
inline constexpr float kPortraitSongRowWidth = 402;
inline constexpr float kPortraitLibraryMaxRowHeight = 90;
inline constexpr float kPortraitLibraryRowPadding = 10;
// Match the landscape gap between a group heading and its neighboring songs.
inline constexpr float kPortraitSongHeadingHeight = 46;
inline constexpr float kPortraitSongArrowScale = .9f;
inline constexpr float kPortraitSongArrowInset = 22;

struct PortraitSongsLayout {
  float width, list_scale;
  static constexpr float tabs_z = kPortraitHubTitleCenter;
  static constexpr float card_height = 52;
  static constexpr float card_z = kPortraitLibraryFooterTop + 3 + card_height / 2;
  static constexpr float list_top = kPortraitLibraryContentTop - kPortraitLibraryButtonHeight - 15;
  static constexpr float list_bottom = card_z + card_height / 2 + kPortraitLibraryGap;
  static constexpr float detail_text_z = card_z - 20;

  float DetailTextX() const { return -width / 2 + 54; }
  float DifficultyX() const { return width / 2 - 35; }
  float DetailTextWidth() const { return width / 2 - 6 - DetailTextX(); }
  // Leave space for the entire five-dot meter and a gap at its left edge.
  float GenreYearWidth() const { return DifficultyX() - 22 - DetailTextX(); }
  float FirstRowZ(float top) const { return top - kPortraitSongRowHeight / 2 * list_scale; }
  int Rows(float top, float bottom, float step = kPortraitSongRowStep) const {
    return 1 + int((top - bottom - kPortraitSongRowHeight * list_scale) / (step * list_scale));
  }
};

inline PortraitSongsLayout PortraitSongs(float aspect) {
  const float width = PortraitLibraryWidth(aspect);
  return {width, width / kPortraitSongListWidth};
}

struct PortraitStoreOfferLayout {
  float width, art_size;
  static constexpr float top = 154, art_top = 94, inset = 12;
  float ArtZ() const { return art_top - art_size / 2; }
  float CreditsTop() const { return art_top - art_size - 25; }
  float ExtrasTop() const { return CreditsTop() - 68; }
  float Bottom() const { return ExtrasTop() - 30; }
  float Left() const { return -width / 2 + inset; }
  float TextWidth() const { return width - 2 * inset; }
};

inline PortraitStoreOfferLayout PortraitStoreOffer(float aspect) {
  const float width = PortraitLibraryWidth(aspect);
  return {width, std::min(width * .74f, 142.f)};
}

// Leave clear space beyond the innermost neon rail and its glow.
inline constexpr float kPortraitDialogContentInset = 18.f;

struct PortraitManageControl {
  const char* name;
  const char* action;
  unsigned hint;
};

enum PortraitManageActionIndex : size_t {
  kPortraitManageBack,
  kPortraitManagePackage,
  kPortraitManageVisibility,
  kPortraitManageDelete,
  kPortraitManageImport,
};

inline constexpr std::array kPortraitManageControls{
    PortraitManageControl{"portrait_manage_back", "kAction_Cancel", 2},
    PortraitManageControl{"portrait_manage_package", "kAction_Start", 4},
    PortraitManageControl{"portrait_manage_visibility", "kAction_Option", 3},
    PortraitManageControl{"portrait_manage_delete", "kAction_ShellOption", 14},
    PortraitManageControl{"portrait_manage_import", "kAction_ViewModify", 5}};
inline constexpr std::array kPortraitManageFooter{
    kPortraitManageBack, kPortraitManageVisibility, kPortraitManageDelete};
#if defined(RB_BLITZ_ANDROID)
inline constexpr bool kPortraitManageHasImport = true;
#else
inline constexpr bool kPortraitManageHasImport = false;
#endif

struct PortraitSongManageLayout {
  PortraitStoreOfferLayout offer;
  static constexpr float footer_height = 36;
  static constexpr float package_z = kPortraitLibraryFooterZ + footer_height + kPortraitLibraryGap;
  static constexpr float bottom = package_z + footer_height / 2 + kPortraitLibraryGap;
  static constexpr float song_title_top = 146, song_title_height = 27, body_bottom = bottom + 9;
  static constexpr float prompt_height = 340, prompt_title_top = 146, prompt_body_top = 108;
  static constexpr float prompt_body_height = 110, prompt_list_top = -12;
  float ListScale() const { return offer.TextWidth() / 420.f; }
  float ListZ() const { return prompt_list_top - kPortraitSongRowHeight * ListScale() / 2; }
  int PromptRows() const {
    const float list_height = prompt_list_top + prompt_height / 2 - 14;
    return std::min(4, 1 + int((list_height - kPortraitSongRowHeight * ListScale()) /
                                (kPortraitSongRowStep * ListScale())));
  }
  float SongTitleSize() const { return std::min(22.f, offer.TextWidth() / 9.f); }
  float BodySize() const { return std::min(13.f, offer.TextWidth() / 11.f); }
  float AlbumZ() const { return offer.CreditsTop() + 15; }
  float GenreZ() const { return AlbumZ() - 14; }
  float YearZ() const { return GenreZ() - 14; }
  float BodyTop() const { return YearZ() - 13; }
  float BodyHeight() const { return BodyTop() - body_bottom; }
  float PromptContentWidth() const { return offer.width - 2 * kPortraitDialogContentInset; }
  float ConfirmationHeight() const { return std::clamp(236.f - offer.TextWidth() * .32f, 166.f, 202.f); }
  float ConfirmationTitleTop() const { return ConfirmationHeight() / 2 - 14; }
  float ConfirmationBodyTop() const { return ConfirmationTitleTop() - 29; }
  float ConfirmationActionZ() const { return -ConfirmationHeight() / 2 + footer_height / 2 +
                                            kPortraitDialogContentInset; }
  float ConfirmationBodyHeight() const { return ConfirmationBodyTop() - ConfirmationActionZ() - 24; }
};

inline PortraitSongManageLayout PortraitSongManage(float aspect) {
  return {PortraitStoreOffer(aspect)};
}

struct PortraitStoreOfferLabel {
  std::string_view name;
  float top, size, height;
};

inline std::array<PortraitStoreOfferLabel, 6> PortraitStoreOfferLabels(
    const PortraitStoreOfferLayout& offer) {
  const float top = offer.CreditsTop();
  return {{{"song.lbl", 147, 23, 23}, {"drm.lbl", 120, 15, 17},
           {"rating.lbl", top, 13, 16}, {"rating_description.lbl", top - 18, 12, 16},
           {"cost.lbl", top - 36, 12, 16}, {"cost_ps3.lbl", top - 54, 12, 16}}};
}

struct PortraitStoreDialogLayout {
  float width;
  float height = 136, text_top = 46, text_height = 60;
  float action_z = -34, action_height = 32;
  float TextWidth() const { return width - 2 * kPortraitDialogContentInset; }
  float ActionWidth() const { return (TextWidth() - 6) / 2; }
  float ActionX() const { return (ActionWidth() + 6) / 2; }
  float SingleWidth() const { return TextWidth(); }
};

inline PortraitStoreDialogLayout PortraitStoreDialog(float aspect) {
  return {std::min(PortraitLibraryWidth(aspect), 260.f)};
}

struct PortraitMessagesLayout {
  float width;
  static constexpr float tabs_z = kPortraitHubTitleCenter, row_height = 42;
  static constexpr float list_z = kPortraitLibraryContentTop - row_height / 2;
  static constexpr float row_step = row_height + kPortraitLibraryGap;
  float icon_size = 28, icon_inset = 22, text_inset = 44;
  static constexpr float detail_top = kPortraitLibraryContentTop - row_step;
  static constexpr float detail_bottom = kPortraitLibraryFooterTop + 2 * kPortraitLibraryGap;
  static constexpr float subject_top = detail_top - kPortraitLibraryInset, subject_height = 32;
  static constexpr float body_top = subject_top - subject_height - 6;
  static constexpr float body_height = body_top - detail_bottom - kPortraitLibraryInset;
  int rows = 1;
};

inline PortraitMessagesLayout PortraitMessages(float aspect) {
  return {PortraitLibraryWidth(aspect)};
}

struct PortraitRecommendationsLayout {
  float width, art_size, navigation_size, carousel_z;
  static constexpr float tabs_z = kPortraitHubTitleCenter;
  static constexpr float inset = kPortraitLibraryInset, hero_top = kPortraitLibraryContentTop;
  static constexpr float type_height = 12, title_height = 18, artist_height = 16;
  static constexpr float info_height = 14, reason_height = 43;
  static constexpr float position_top = hero_top - inset, position_height = 12;
  float leaderboard_title_top = -125, leaderboard_z = -148, leaderboard_step = 17;
  float TypeTop() const { return carousel_z - art_size / 2 - 7; }
  float HeroBottom() const { return TypeTop() - type_height - 6; }
  float DetailsTop() const { return HeroBottom() - kPortraitLibraryGap; }
  float TitleTop() const { return DetailsTop() - inset; }
  float ArtistTop() const { return TitleTop() - title_height - 3; }
  float InfoTop() const { return ArtistTop() - artist_height - 2; }
  float ReasonTop() const { return InfoTop() - info_height - 5; }
  float DetailsBottom() const { return ReasonTop() - reason_height - inset; }
  float Left() const { return -width / 2 + inset; }
  float TextWidth() const { return width - 2 * inset; }
  float PositionWidth() const { return std::min(44.f, -Left() - art_size / 2 - 4); }
  float NavigationX() const { return (width - navigation_size) / 2; }
};

inline PortraitRecommendationsLayout PortraitRecommendations(float aspect) {
  const float width = PortraitLibraryWidth(aspect);
  const float art_size = std::min(width * .48f, 112.f);
  return {width, art_size, std::min(width * .21f, 36.f), kPortraitLibraryContentTop - 8 - art_size / 2};
}

struct PortraitPowerupsLayout {
  float width, category_scale, choices_scale;
  float title_z = 188;
  float card_z = 128, card_height = 56;
  float categories_z = 44, choices_z = -45;
  float currency_z = -150, currency_height = 28;
  float name_z = 100, description_z = 35;
  float details_z = 50, details_height = 180, description_height = 100;
  int choices = 3;
  float CategoryCaptionZ() const { return categories_z - 45 * category_scale - 14; }
  float InfoZ() const { return choices_z - 30 * choices_scale - 18; }
};

inline PortraitPowerupsLayout PortraitPowerups(float aspect) {
  const float width = std::min(PortraitSplash(aspect).width * .92f, 270.f);
  // Three 50-unit icons at 64-unit spacing, plus both 32-unit page arrows.
  return {width, width / 360, width / 260};
}

inline float PortraitPromptScale(float aspect) {
  return std::min(PortraitSplash(aspect).width * .84f / 350.f, 1.f);
}

// Centered within pause.lbl, above the first action in both layouts.
inline constexpr float kConfirmationPromptBodyHeight = 120;

inline constexpr float kPromptShadeOpacity = .90f;

struct PortraitConfirmationGeometry {
  float width;
  float TextWidth() const { return width - 20.f; }
};

inline PortraitConfirmationGeometry PortraitConfirmationLayout(float aspect) {
  return {PortraitSplash(aspect).width * .84f};
}

inline constexpr float ConfirmationPromptButtonTextWidth(bool portrait) {
  // The authored portrait button has 16 units of padding per side.
  // Landscape uses the stock list_popup label's 335-unit slot.
  return portrait ? kPortraitMenuButtonWidth - 32.f : 335.f;
}

struct PortraitSongLoadingLayout {
  float scene_scale;
  float tip_width, tip_size;
  float powerup_step, powerup_radius, powerup_name_width, powerup_name_size;
  float status_width, status_size;
  static constexpr float tip_z = 142, tip_height = 188;
  // Center the icon and its caption as a unit for a typical one-line name.
  static constexpr float powerup_z = 12, powerup_name_height = 54;
  static constexpr float spinner_z = -138, status_z = -163, status_height = 60;
};

inline PortraitSongLoadingLayout PortraitSongLoading(float aspect) {
  const float width = PortraitSplash(aspect).width;
  const float scene_scale = width / 640;
  return {scene_scale, width * .93f, std::min(width * .07f, 17.5f),
          width * .31f, std::min(72 * scene_scale, 29.f), width * .30f,
          std::min(width * .051f, 13.5f), width * .86f, std::min(width * .096f, 23.f)};
}

struct PortraitLoadingLayout {
  float width, logo_scale, logo_z;
  float text_width, text_size, button_width, button_x, button_scale;
  float bar_width, bar_height, bar_gap, text_bottom_z, percent_z;
};

inline PortraitLoadingLayout PortraitLoading(float aspect) {
  const auto splash = PortraitSplash(aspect);
  const float width = splash.width;
  const float button_width = (364.5f * splash.list_scale - 10) / 2;
  // The native 256 x 32 frame and animated fill share an 8:1 aspect.
  const float bar_width = width * .5f;
  return {width, splash.logo_scale, splash.title_logo_z,
          width * .84f, 18 * splash.list_scale / .55f, button_width, (button_width + 10) / 2,
          1, bar_width, bar_width / 8, 3,
          kPortraitStatusTextBottomZ, -167.5f};
}

struct PortraitSettingsLayout {
  float content_scale;
  float back_width;
  float back_top = -182;
  float back_bottom = -212;
};

inline PortraitSettingsLayout PortraitSettings(float aspect) {
  const auto menu = PortraitSplash(aspect);
  return {menu.list_scale, 364.5f * menu.list_scale * .55f};
}

struct PortraitCalibrationAction {
  float x, z, width, height;
};

inline PortraitCalibrationAction PortraitHubArrowTarget(const PortraitSongsLayout& layout, bool right) {
  // Leave a gap above the song tools while making near-edge taps easier to hit.
  return {(right ? 1.f : -1.f) * (layout.width / 2 - kPortraitSongArrowInset),
          layout.tabs_z, 68, 56};
}

inline PortraitCalibrationAction PortraitLibraryButton(float width, size_t index, size_t count, float z) {
  const float cell = (width - kPortraitLibraryGap * (count - 1)) / count;
  return {(float(index) - float(count - 1) / 2) * (cell + kPortraitLibraryGap),
          z, cell, kPortraitLibraryButtonHeight};
}

inline PortraitCalibrationAction PortraitSongTool(float aspect, bool search) {
  return PortraitLibraryButton(PortraitLibraryWidth(aspect), search ? 1 : 0, 2,
                               kPortraitLibraryContentTop - kPortraitLibraryButtonHeight / 2);
}

inline PortraitCalibrationAction PortraitLibraryFooter(float aspect, size_t index, size_t count) {
  return PortraitLibraryButton(PortraitLibraryWidth(aspect), index, count, kPortraitLibraryFooterZ);
}

inline PortraitCalibrationAction PortraitManageAction(float aspect, size_t index,
                                                        bool has_import = kPortraitManageHasImport) {
  const float width = PortraitLibraryWidth(aspect);
  constexpr float height = PortraitSongManageLayout::footer_height;
  if (index == kPortraitManagePackage || index == kPortraitManageImport) {
    constexpr float z = PortraitSongManageLayout::package_z;
    if (!has_import) return {0, z, width, height};
    const float available = width - kPortraitLibraryGap;
    const float cell = available * (index == kPortraitManagePackage ? .6f : .4f);
    const float x = (width - cell) / 2 * (index == kPortraitManagePackage ? -1 : 1);
    return {x, z, cell, height};
  }
  const auto footer = std::ranges::find(kPortraitManageFooter, index);
  auto slot = PortraitLibraryFooter(aspect, footer - kPortraitManageFooter.begin(),
                                    kPortraitManageFooter.size());
  slot.height = height;
  return slot;
}

inline size_t PortraitManageMoveFocus(size_t index, unsigned enabled, int direction, bool vertical) {
  const auto available = [enabled](size_t action) { return (enabled & (1u << action)) != 0; };
  const auto footer = std::ranges::find(kPortraitManageFooter, index);
  const bool in_footer = footer != kPortraitManageFooter.end();
  if (vertical) {
    if (direction > 0 && !in_footer) return kPortraitManageBack;
    if (direction < 0 && in_footer) {
      if (available(kPortraitManagePackage)) return kPortraitManagePackage;
      if (available(kPortraitManageImport)) return kPortraitManageImport;
    }
  } else if (in_footer) {
    const int pos = int(footer - kPortraitManageFooter.begin());
    const int count = int(kPortraitManageFooter.size());
    for (int i = 1; i < count; ++i) {
      const auto next = kPortraitManageFooter[(pos + count + direction * i) % count];
      if (available(next)) return next;
    }
  } else {
    const auto next = index == kPortraitManagePackage ? kPortraitManageImport : kPortraitManagePackage;
    if (available(next)) return next;
  }
  return index;
}

inline PortraitCalibrationAction PortraitManagePromptAction(float aspect, bool cancel, bool single,
                                                             bool portrait = true) {
  if (!portrait) return {0, cancel || single ? -32.f : -62.f, 350.f, 26.f};
  const auto layout = PortraitSongManage(aspect);
  auto slot = PortraitLibraryButton(layout.PromptContentWidth(), cancel ? 0 : single ? 0 : 1,
                                    single ? 1 : 2, layout.ConfirmationActionZ());
  slot.height = ui::PortraitSongManageLayout::footer_height;
  return slot;
}


inline const char* PortraitRecommendationFooterSurface(size_t index) {
  constexpr std::array<const char*, 2> names{"portrait_rec_action_0", "portrait_rec_action_1"};
  return index < names.size() ? names[index] : "";
}

// Keep the native calibration footer's changing actions in separate touch areas.
inline PortraitCalibrationAction PortraitCalibrationFooter(float aspect, size_t index) {
  const float width = (364.5f * PortraitSplash(aspect).list_scale - 10) / 2;
  return {index < 2 ? (index ? 1.f : -1.f) * (width + 10) / 2 : 0.f,
          index < 2 ? -197.f : -159.f, width, 30};
}

inline PortraitCalibrationAction PortraitFooterAction(float aspect, size_t index, size_t count) {
  // Back and Next share the lower row; Retry occupies its own row above them.
  if (count > 2) return PortraitCalibrationFooter(aspect, index);
  const float row = 364.5f * PortraitSplash(aspect).list_scale;
  const float width = count == 1 ? row * .55f : (row - 10) / 2;
  return {count == 1 ? 0.f : (index ? 1.f : -1.f) * (width + 10) / 2,
          -197, width, 30};
}

inline const char* PortraitFooterSurface(size_t index, size_t count) {
  if (count > 2) return index == 0 ? "portrait_confirm" : index == 1 ? "portrait_back" : "portrait_retry";
  return index == 0 ? "portrait_confirm" : "portrait_back";
}

inline bool PortraitControlsScene(std::string_view scene) {
  scene = scene.substr(scene.find_last_of('/') + 1);
  if (scene.ends_with(".milo")) scene.remove_suffix(5);
  return scene == "controller_config" ||
         scene == "cal_welcome" || scene == "cal_auto" || scene == "cal_manual" ||
         scene == "cal_quick" || scene == "cal_complete" || scene == "cal_failed";
}

inline bool PortraitSettingsScene(std::string_view scene) {
  return scene == "settings_menu.milo" || scene == "settings_menu_pause.milo" ||
         scene == "../options_menu/settings_tutorials.milo" ||
         scene == "../av_options/settings_scale.milo" ||
         scene == "../av_options/settings_scale_pause.milo" ||
         scene == "av_options.milo" || scene == "credits.milo";
}

inline bool PortraitControlsPanel(std::string_view panel) {
  return (panel.ends_with("_panel") && PortraitControlsScene(panel.substr(0, panel.size() - 6))) ||
         panel == "cal_audio_panel" || panel == "cal_visuals_panel" ||
         panel == "cal_hw_audio_panel" || panel == "cal_hw_visuals_panel" ||
         panel == "cal_manual_audio_panel" || panel == "cal_manual_video_panel";
}

// Confirmation scenes are also used by settings under private file aliases.
// Recognize the authored scene so new prompts using that scene inherit portrait.
inline bool ConfirmationPromptScene(std::string_view scene) {
  return scene == "confirmation_message" || scene == "confirmation_message_mobile" ||
         scene == "confirmation_message_mobile.milo" ||
         scene == "../pause/confirmation_message_mobile.milo" || scene == "settings_confirmation" ||
         scene == "settings_confirmation_pause" ||
         scene == "../pause/settings_confirmation.milo" ||
         scene == "../pause/settings_confirmation_pause.milo";
}

inline bool PortraitPromptScene(std::string_view scene) {
  return scene == "error_general" || ConfirmationPromptScene(scene);
}

inline bool PortraitStoreScreen(std::string_view screen) {
  return screen == "store_menu_screen" || screen == "store_browser_screen" || screen == "store_info_screen";
}

inline constexpr std::array<std::string_view, 5> kPortraitLibraryScreens{
    "song_select_screen", "store_menu_screen", "store_browser_screen",
    "inbox_screen", "recommendation_screen"};

inline bool PortraitLibraryScreen(std::string_view screen) {
  return std::find(kPortraitLibraryScreens.begin(), kPortraitLibraryScreens.end(), screen) !=
      kPortraitLibraryScreens.end();
}

inline bool PortraitLibraryTransition(std::string_view screen) {
  if (!screen.starts_with("trans_")) return false;
  screen.remove_prefix(6);
  for (const auto source : kPortraitLibraryScreens) {
    if (!screen.starts_with(source) || screen.size() <= source.size() || screen[source.size()] != '_') continue;
    const auto destination = screen.substr(source.size() + 1);
    return PortraitLibraryScreen(destination);
  }
  return false;
}

inline bool PortraitLibraryBackgroundTitle(std::string_view name) {
  return name == "main_Home.lbl" || name == "main_my_songs.lbl" || name == "main_store.lbl" ||
      name == "main_inbox.lbl" || name == "main_new_msg.lbl" || name == "offline_Mysongs.lbl";
}

inline bool PortraitResultsBreakdown(std::string_view screen) {
  return screen == "results_breakdown_screen";
}

inline bool PortraitResultsBreakdownVisible(std::string_view screen) {
  return PortraitResultsBreakdown(screen) ||
      (screen.starts_with("trans_") && screen.ends_with("_results_breakdown_screen"));
}

inline constexpr std::array<std::string_view, 6> kPortraitResultsScreens{
    "results_breakdown_screen", "song_results_screen", "career_results_screen",
    "results_unlock_screen", "leaderboard_results_screen", "apology_results_screen"};

inline bool PortraitResultsScreen(std::string_view screen) {
  return std::ranges::find(kPortraitResultsScreens, screen) != kPortraitResultsScreens.end();
}

inline bool PortraitResultsTransition(std::string_view screen) {
  if (!screen.starts_with("trans_")) return false;
  screen.remove_prefix(6);
  for (const auto name : kPortraitResultsScreens) {
    if (screen.size() <= name.size()) continue;
    if ((screen.starts_with(name) && screen[name.size()] == '_') ||
        (screen.ends_with(name) && screen[screen.size() - name.size() - 1] == '_')) return true;
  }
  return false;
}

inline constexpr std::array kResultsInstruments{
    std::pair{"D", "drums"}, std::pair{"B", "bass"}, std::pair{"G", "guitar"},
    std::pair{"K", "key"}, std::pair{"V", "vocals"}};

struct PortraitResultsLayout {
  float width, canvas_width;
  static constexpr float top = 226, bottom = -226;
  static constexpr float title_text_size = 18;
  static constexpr float title_z = 180, title_height = 56, score_z = 123, stars_z = 77;
  static constexpr float rail_top = 43, rail_bottom = -178;
  static constexpr float powerup_icon_z = -94, powerup_name_z = -132, powerup_score_z = -153;
  static constexpr float footer_z = -206, footer_height = 36, footer_gap = 6;
  static constexpr float accuracy_title_z = 15, accuracy_value_x = 16;
  static constexpr float accuracy_icon_x = -23, accuracy_icon_scale = 1.24f;

  float PowerupX(size_t index) const { return (float(index) - 1) * width / 3; }
  float PowerupScale() const { return std::min(.72f, (width / 3 - 8) / 75); }
  float StarsScale() const { return std::min(.80f, (width - 8) / 280); }
  float RowZ(size_t index) const { return 24 - 26 * float(index); }
  float AccuracyZ(size_t index) const { return -16 - 29 * float(index); }
  float BackdropWidth(const PortraitViewport& viewport) const {
    const float visible = viewport.height > 0 ? 480 * viewport.width / viewport.height : canvas_width;
    // The native texture includes transparent rounded ends. Put both ends outside the viewport.
    return std::max(visible, canvas_width) * 1.16f;
  }
  PortraitCalibrationAction Indicator(size_t index) const {
    return {index ? 15.f : -15.f, -166, 22, 3};
  }
  PortraitCalibrationAction Footer(size_t index, size_t count) const {
    const float cell = (width - footer_gap * float(count - 1)) / float(count);
    return {(float(index) - float(count - 1) / 2) * (cell + footer_gap),
            footer_z, cell, footer_height};
  }
};

inline PortraitResultsLayout PortraitResults(float aspect) {
  return {std::min(PortraitLibraryWidth(aspect), 320.f), PortraitSplash(aspect).width};
}

inline std::string_view PortraitLibraryPanelScreen(std::string_view panel, bool store_browser = false) {
  if (panel == "songselect") return store_browser ? "store_browser_screen" : "song_select_screen";
  if (panel == "StoreMainPanel" || panel == "StoreMenuPanel") return "store_menu_screen";
  if (panel == "storedetails") return "store_browser_screen";
  if (panel == "InboxPanel") return "inbox_screen";
  if (panel == "RecommendationsPanel") return "recommendation_screen";
  return {};
}

// Panels with authored portrait content fill the surface, including modal
// prompts. Other menus keep their existing fitted presentation.
inline bool PortraitSplashScreen(std::string_view screen, std::string_view panel,
                                std::string_view scene = {}) {
  // Score submission has a centered spinner. Keep the compact target while
  // switching to the interface profile and animating in the breakdown.
  return PortraitStoreScreen(screen) || PortraitLibraryTransition(screen) ||
         screen == "submit_results_screen" || PortraitResultsBreakdownVisible(screen) ||
         (screen == "splash_screen" && panel == "splash_panel") ||
         (screen == "autosave_warning_screen" && panel == "autosave_warning_panel") ||
         (screen == "server_connect_screen" && panel == "server_connect_panel") ||
         (screen == "loading_screen" && panel == "loading_panel") ||
         panel == "pause_panel" ||
         panel == "pause_exit_game_panel" || panel == "error_popup_panel" ||
         panel == "rbbz_download_panel" || panel == "rbbz_search_loading_panel" ||
         panel == "rbbz_library_panel" ||
         panel == "rbbz_song_manage_panel" || panel == "rbbz_store_manage_panel" ||
         panel == "av_options_panel" || panel == "credits_panel" || panel == "tutorials_panel" ||
         (screen == "song_select_screen" && panel == "song_select_panel") ||
         (screen == "inbox_screen" && panel == "inbox_panel") ||
         (screen == "recommendation_screen" && panel == "recommendation_panel") ||
         (screen == "career_leaderboard_screen" && panel == "career_leaderboard_panel") ||
         (screen == "powerup_select_screen" && panel == "powerup_select_panel") ||
         PortraitSettingsScene(scene) ||
         PortraitControlsScene(scene) ||
         PortraitControlsPanel(panel) ||
         PortraitPromptScene(scene);
}

inline bool CropPortraitInterface(std::string_view screen, bool authored, bool compact,
                                  bool already_cropped) {
  // The presenter can repaint the last wide autosave output while the guest
  // builds the first compact splash frame. Keep both at full viewport height.
  return authored && (!compact || (already_cropped && screen == "splash_screen"));
}

}  // namespace rb_blitz::ui
