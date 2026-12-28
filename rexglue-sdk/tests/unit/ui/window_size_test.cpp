// Copyright 2026. Released under the BSD license - see LICENSE.
#include "rex_test.h"
#include <rex/ui/window.h>
#include "ui/resolution_preset.h"
#include "ui/sdl3/window_size.h"
#include <limits>
REX_TEST_CASE("startup resolutions and raw client sizes keep backing pixel intent", "[ui][window_size]") {
  for (auto preset : {"1080p", "1920x1080", "4k"}) {
    rex::i32 width = 0, height = 0;
    REQUIRE(rex::ui::TryParseResolutionPreset(preset, width, height));
    rex::ui::WindowConfig config;
    config.width = static_cast<rex::u32>(width);
    config.height = static_cast<rex::u32>(height);
    for (float density : {1.0f, 2.0f, 3.0f}) {
      const auto cocoa = rex::ui::detail::ResolveWindowCoordinates(config.width, config.height, true, density);
      CHECK(cocoa.width * density == width);
      CHECK(cocoa.height * density == height);
      const auto windows = rex::ui::detail::ResolveWindowCoordinates(config.width, config.height, false, density);
      CHECK(windows.width == width);
      CHECK(windows.height == height);
    }
  }
  const auto fitted = rex::ui::detail::ResolveWindowCoordinates(2373, 1001, true, 2.0f);
  CHECK(fitted.width == 1187);
  CHECK(fitted.height == 501);
  CHECK(rex::ui::detail::ResolveWindowCoordinates(1280, 720, true, 0).width == 1280);
  CHECK(rex::ui::detail::ResolveWindowCoordinates(1280, 720, true,
      std::numeric_limits<float>::quiet_NaN()).width == 1280);
}
