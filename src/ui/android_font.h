// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <filesystem>

#include <imgui.h>

namespace rb_blitz::ui {

inline ImFont* LoadAndroidFontFile(ImFontAtlas* atlas, const std::filesystem::path& path,
                                   float size, const ImWchar* ranges = nullptr,
                                   const ImFontConfig* config = nullptr) {
  std::error_code error;
  if (!atlas || !std::filesystem::is_regular_file(path, error)) return nullptr;
  return atlas->AddFontFromFileTTF(path.string().c_str(), size, config, ranges);
}

// Selawik is a redistributable Segoe UI-compatible face. Extend its original
// character coverage with Liberation Sans for the caption's remaining glyphs.
inline ImFont* LoadAndroidCaptionFont(ImFontAtlas* atlas, const std::filesystem::path& directory,
                                      float size, const ImWchar* ranges) {
  const auto fallback_path = directory / "LiberationSans-Regular.ttf";
  auto* font = LoadAndroidFontFile(atlas, directory / "Selawik-Regular.ttf", size, ranges);
  if (!font) return LoadAndroidFontFile(atlas, fallback_path, size, ranges);
  ImFontConfig fallback;
  fallback.MergeMode = true;
  fallback.DstFont = font;
  LoadAndroidFontFile(atlas, fallback_path, size, ranges, &fallback);
  return font;
}

struct AndroidKeyboardFonts {
  ImFont* regular;
  ImFont* heading;
};

// Match the two Windows font roles: condensed bold prompts and bold headings.
inline AndroidKeyboardFonts LoadAndroidKeyboardFonts(ImFontAtlas* atlas,
                                                     const std::filesystem::path& directory,
                                                     float size) {
  return {LoadAndroidFontFile(atlas, directory / "RobotoCondensed-Bold.ttf", size),
          LoadAndroidFontFile(atlas, directory / "LiberationSans-Bold.ttf", size)};
}

}  // namespace rb_blitz::ui
