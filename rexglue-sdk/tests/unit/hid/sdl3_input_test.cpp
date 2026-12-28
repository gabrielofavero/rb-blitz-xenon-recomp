/**
 * @file        tests/unit/hid/sdl3_input_test.cpp
 *
 * @copyright   Copyright (c) 2026 Tom Clay <tomc@tctechstuff.com>
 *              All rights reserved.
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include "rex_test.h"

#include <vector>
#include <algorithm>
#include <array>
#include <SDL3/SDL.h>

#include <rex/driver.h>
#include <rex/driver_context.h>
#include <rex/driver_registration.h>
#include <rex/hid/input_driver.h>
#include <rex/logging/logger.h>
#include <rex/setting.h>
#include <rex/settings_registry.h>
#include <rex/utility.h>

#include "base/driver_context.h"
#include "base/module_group.h"
#include "base/module_registration.h"

namespace {

class TrackingContext final : public rex::IDriverContext {
 public:
  rex::ISettingsRegistry& GetSettingsRegistry() override { return REX_SETTINGS(); }
  rex::ILogger& GetLogger() override { return REX_LOGGER(); }
  rex::Result<void> RunOnUIThread(rex::MoveOnlyFunction<void()> fn) override {
    fn();
    return rex::Ok();
  }
  void PostToUIThread(rex::MoveOnlyFunction<void()> fn) override {
    posted.push_back(std::move(fn));
  }

  void RunPosted() {
    std::vector<rex::MoveOnlyFunction<void()>> run;
    run.swap(posted);
    for (auto& fn : run) {
      fn();
    }
  }

  std::vector<rex::MoveOnlyFunction<void()>> posted;
};

struct Fixture {
  Fixture() {
    REQUIRE(group.Load("rexhid-sdl3").has_value());
    REQUIRE(group.Connect().has_value());
  }

  std::unique_ptr<rex::hid::IInputDriver> Create() {
    for (const rex::DriverRegistration* registration :
         rex::test::GetRegistrations(group, rex::DriverType::kInput)) {
      if (registration->name == "sdl3") {
        std::unique_ptr<rex::IDriver> driver = registration->create();
        return std::unique_ptr<rex::hid::IInputDriver>(
            static_cast<rex::hid::IInputDriver*>(driver.release()));
      }
    }
    return nullptr;
  }

  rex::ModuleGroup group;
};

}  // namespace

REX_TEST_CASE_METHOD(Fixture, "sdl3 devices are live after Initialize", "[hid][sdl3]") {
  auto driver = Create();
  REQUIRE(driver);
  TrackingContext context;
  const u64 before = driver->GetDeviceRevision();
  REQUIRE(driver->Initialize(context).has_value());
  CHECK(driver->GetDeviceRevision() > before);

  driver->Shutdown();
  context.RunPosted();
}

REX_TEST_CASE_METHOD(Fixture,
                     "mappings file setting is hid.sdl.mappings_file with alias from "
                     "hid.mappings_file",
                     "[hid][sdl3]") {
  auto driver = Create();
  REQUIRE(driver);
  rex::AppDriverContext context(REX_SETTINGS(), REX_LOGGER());
  REQUIRE(driver->Initialize(context).has_value());

  auto found = REX_SETTINGS().Find("hid.sdl.mappings_file");
  REQUIRE(found.has_value());
  REQUIRE(REX_SETTINGS()
              .SetText(rex::SettingLayer::kTitle, "hid.mappings_file", "pads.txt")
              .has_value());
  CHECK((*found)->GetText() == "pads.txt");

  driver->Shutdown();
}

REX_TEST_CASE_METHOD(Fixture, "SDL extras retain distinct identities and availability",
                     "[hid][sdl3][title_input]") {
  auto driver = Create();
  REQUIRE(driver);
  auto* extras = dynamic_cast<rex::hid::IExtraButtons*>(driver.get());
  REQUIRE(extras);
  TrackingContext context;
  REQUIRE(driver->Initialize(context));
  auto shutdown = rex::ScopeGuard([&] { driver->Shutdown(); context.RunPosted(); });
  SDL_VirtualJoystickDesc desc;
  SDL_INIT_INTERFACE(&desc);
  desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
  desc.name = "Distinct extras fixture";
  desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
  const std::array buttons = {
      SDL_GAMEPAD_BUTTON_MISC1, SDL_GAMEPAD_BUTTON_MISC2, SDL_GAMEPAD_BUTTON_TOUCHPAD,
      SDL_GAMEPAD_BUTTON_LEFT_PADDLE1, SDL_GAMEPAD_BUTTON_LEFT_PADDLE2,
      SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1, SDL_GAMEPAD_BUTTON_RIGHT_PADDLE2};
  desc.button_mask = (1u << SDL_GAMEPAD_BUTTON_COUNT) - 1;
  const auto instance = SDL_AttachVirtualJoystick(&desc);
  REQUIRE(instance != 0);
  auto detach = rex::ScopeGuard([&] { SDL_DetachVirtualJoystick(instance); });
  auto* joystick = SDL_OpenJoystick(instance);
  REQUIRE(joystick);
  auto close = rex::ScopeGuard([&] { SDL_CloseJoystick(joystick); });
  SDL_UpdateJoysticks();
  SDL_PumpEvents();
  context.RunPosted();
  std::vector<rex::hid::PadDevice> devices;
  driver->EnumerateDevices(devices);
  auto found = std::ranges::find(devices, "Distinct extras fixture", &rex::hid::PadDevice::name);
  REQUIRE(found != devices.end());
  const auto id = found->id;
  REQUIRE(extras->GetExtraButtonState(id));
  CHECK(extras->GetExtraButtonState(id)->available == 0x7F);
  for (u8 i = 0; i < buttons.size(); ++i) {
    REQUIRE(SDL_SetJoystickVirtualButton(joystick, buttons[i], true));
    SDL_UpdateJoysticks();
    SDL_PumpEvents();
    const auto reading = extras->GetExtraButtonState(id);
    REQUIRE(reading);
    CHECK(reading->held == (1u << i));
    REQUIRE(driver->GetDeviceState(id));
    CHECK(driver->GetDeviceState(id)->buttons == 0);
    REQUIRE(SDL_SetJoystickVirtualButton(joystick, buttons[i], false));
    SDL_UpdateJoysticks();
    SDL_PumpEvents();
    CHECK(extras->GetExtraButtonState(id)->held == 0);
  }
}
