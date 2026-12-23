// SPDX-License-Identifier: GPL-2.0-only
#include "ui/android_font.h"
#include "ui/help_layout.h"

#include <cfloat>
#include <cstdio>
#include <string>

int main(int argc, char** argv) {
  if (argc != 2) return 1;
  const std::filesystem::path directory = argv[1];
  ImGui::CreateContext();
  auto* atlas = ImGui::GetIO().Fonts;
  atlas->AddFontDefault();
  static const ImWchar ranges[] = {0x20, 0x024F, 0x0370, 0x052F, 0x2000, 0x206F, 0};
  const bool refused = !rb_blitz::ui::LoadAndroidCaptionFont(atlas, directory / "missing", 96, ranges);
  auto* caption = rb_blitz::ui::LoadAndroidCaptionFont(atlas, directory, 96, ranges);
  const auto keyboard = rb_blitz::ui::LoadAndroidKeyboardFonts(atlas, directory, 64);
  if (!refused || !caption || !keyboard.regular || !keyboard.heading) {
    std::fprintf(stderr, "Android font atlas could not load the packaged faces\n");
    ImGui::DestroyContext();
    return 1;
  }

  unsigned char* pixels;
  int width, height;
  atlas->GetTexDataAsAlpha8(&pixels, &width, &height);
  bool ok = pixels && width > 0 && height > 0;
  // The primary face owns Latin glyphs; the merged face supplies the Cyrillic
  // glyphs absent from the original Selawik binary.
  const auto* primary = caption->GetFontBaked(96)->FindGlyphNoFallback('A');
  const auto* fallback = caption->GetFontBaked(96)->FindGlyphNoFallback(0x0416);
  ok &= primary && primary->SourceIdx == 0 && fallback && fallback->SourceIdx == 1;
  for (auto* font : {caption, keyboard.regular, keyboard.heading}) {
    const auto narrow = font->CalcTextSizeA(24, FLT_MAX, 0, "iiii").x;
    const auto wide = font->CalcTextSizeA(24, FLT_MAX, 0, "WWWW").x;
    ok &= narrow > 0 && wide > 2 * narrow;
  }
  constexpr char prompt[] = "Achievement Unlocked";
  const float condensed = keyboard.regular->CalcTextSizeA(24, FLT_MAX, 0, prompt).x;
  const float bold = keyboard.heading->CalcTextSizeA(24, FLT_MAX, 0, prompt).x;
  ok &= condensed < bold;

  // Check the actual new caption face inside the reserved strip in both
  // orientations, including every caption size and wrapped long text.
  using namespace rb_blitz::ui::help;
  constexpr std::string_view sample =
      "Keep your settings until the next song, then return to the menu to apply the changes.";
  for (const auto viewport : {ImVec2(1216, 760), ImVec2(360, 640), ImVec2(640, 360)}) {
    for (const char* size : {"normal", "big", "biggest"}) {
      const auto layout = LayoutCaption(viewport.x, viewport.y, size);
      const auto lines = WrapCaption(sample,
          [&](const char* begin, const char* end) {
            return caption->CalcWordWrapPosition(layout.font_size, begin, end, layout.TextWidth());
          },
          [&](std::string_view line) {
            return caption->CalcTextSizeA(layout.font_size, FLT_MAX, 0,
                                          line.data(), line.data() + line.size()).x;
          });
      std::string reassembled;
      for (const auto& line : lines) {
        if (!reassembled.empty()) reassembled += ' ';
        reassembled += line.text;
        ok &= line.width <= layout.TextWidth() + .01f;
      }
      ok &= reassembled == sample;
      const float panel_height = layout.font_size * std::min(lines.size(), layout.LineCapacity()) +
                                 2 * layout.pad_y;
      ok &= panel_height <= layout.bottom - layout.top + .001f;
    }
  }
  std::printf("Android font atlas: %s / %s / %s, %dx%d; prompt widths %.2f / %.2f\n",
              caption->GetDebugName(), keyboard.regular->GetDebugName(),
              keyboard.heading->GetDebugName(), width, height, condensed, bold);
  if (!ok) std::fprintf(stderr, "Android fonts lost coverage or caption fit\n");
  ImGui::DestroyContext();
  return ok ? 0 : 1;
}
