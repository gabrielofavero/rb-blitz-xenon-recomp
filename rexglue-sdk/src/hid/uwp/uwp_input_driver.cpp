#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <format>
#include <limits>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

#include <windows.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Gaming.Input.h>

#include <rex/driver_module.h>
#include <rex/hid/input_driver.h>
#include <rex/hid/input_system.h>
#include <rex/logging/log_category.h>

namespace rex::hid::uwp {
namespace {

using winrt::Windows::Gaming::Input::Gamepad;
using winrt::Windows::Gaming::Input::GamepadButtons;
using winrt::Windows::Gaming::Input::GamepadReading;
using winrt::Windows::Gaming::Input::GamepadVibration;
using winrt::Windows::Gaming::Input::RawGameController;

constexpr auto kHotplugInterval = std::chrono::milliseconds(250);
constexpr u16 kWirelessCapability = 0x0002;
constexpr auto kStickCapabilityMask = static_cast<i16>(0xFFFFu);

constexpr std::pair<GamepadButtons, PadButton> kButtons[] = {
    {GamepadButtons::DPadUp, kPadDPadUp},
    {GamepadButtons::DPadDown, kPadDPadDown},
    {GamepadButtons::DPadLeft, kPadDPadLeft},
    {GamepadButtons::DPadRight, kPadDPadRight},
    {GamepadButtons::Menu, kPadStart},
    {GamepadButtons::View, kPadBack},
    {GamepadButtons::LeftThumbstick, kPadLeftThumb},
    {GamepadButtons::RightThumbstick, kPadRightThumb},
    {GamepadButtons::LeftShoulder, kPadLeftShoulder},
    {GamepadButtons::RightShoulder, kPadRightShoulder},
    {GamepadButtons::A, kPadA},
    {GamepadButtons::B, kPadB},
    {GamepadButtons::X, kPadX},
    {GamepadButtons::Y, kPadY},
};

Error NotConnected() {
  return Error(ErrorCategory::kNotFound, "the pad disconnected");
}

i16 Stick(double value) {
  constexpr auto kMax = std::numeric_limits<i16>::max();
  constexpr auto kMin = std::numeric_limits<i16>::min();
  value = std::clamp(value, -1.0, 1.0);
  return static_cast<i16>(std::lround(value * (value < 0 ? -kMin : kMax)));
}

u8 Trigger(double value) {
  return static_cast<u8>(std::lround(std::clamp(value, 0.0, 1.0) * std::numeric_limits<u8>::max()));
}

PadState ReadPad(const GamepadReading& reading) {
  PadState state;
  for (const auto& [native, target] : kButtons) {
    if ((reading.Buttons & native) != GamepadButtons::None) {
      state.buttons |= target;
    }
  }
  state.left_trigger = Trigger(reading.LeftTrigger);
  state.right_trigger = Trigger(reading.RightTrigger);
  state.thumb_lx = Stick(reading.LeftThumbstickX);
  state.thumb_ly = Stick(reading.LeftThumbstickY);
  state.thumb_rx = Stick(reading.RightThumbstickX);
  state.thumb_ry = Stick(reading.RightThumbstickY);
  return state;
}

struct PadSlot {
  Gamepad gamepad{nullptr};
  winrt::hstring remembered_id;
  PadDevice device;
};

struct NewPad {
  Gamepad gamepad{nullptr};
  winrt::hstring non_roamable_id;
  PadDevice device;
};

NewPad DescribePad(const Gamepad& pad) {
  NewPad candidate;
  candidate.gamepad = pad;
  candidate.device.name = "Xbox Controller";
  candidate.device.info.type = PadType::kXOne;
  try {
    if (const auto raw = RawGameController::FromGameController(pad)) {
      candidate.non_roamable_id = raw.NonRoamableId();
      candidate.device.info.vendor = raw.HardwareVendorId();
      candidate.device.info.product = raw.HardwareProductId();
      if (const auto name = raw.DisplayName(); !name.empty()) {
        candidate.device.name = winrt::to_string(name);
      }
    }
  } catch (const winrt::hresult_error&) {
    // Some gamepads cannot expose raw metadata. The standard gamepad stays usable.
  }
  return candidate;
}

class UwpInputDriver final : public IInputDriver {
 public:
  ~UwpInputDriver() override { Shutdown(); }

  std::string_view GetName() const override { return "uwp"; }

  Result<void> Initialize(IDriverContext&) override {
    try {
      RefreshDevices();
    } catch (const winrt::hresult_error& error) {
      return Err(ErrorCategory::kPlatform,
                 std::format("Windows.Gaming.Input enumeration failed (0x{:08X})",
                             static_cast<u32>(error.code().value)));
    }
    poll_ = std::jthread([this](std::stop_token stop) { Poll(stop); });
    return Ok();
  }

  void Shutdown() override {
    if (poll_.joinable()) {
      poll_.request_stop();
      poll_.join();
    }
    std::array<PadSlot, IInputSystem::kMaxUsers> retired;
    {
      std::lock_guard lock(slots_mutex_);
      retired.swap(slots_);
    }
    for (auto& slot : retired) {
      if (slot.gamepad) {
        try {
          slot.gamepad.Vibration(GamepadVibration{});
        } catch (const winrt::hresult_error&) {
          // The controller may already have been removed.
        }
      }
    }
  }

  u64 GetDeviceRevision() const override { return revision_.load(); }

  void EnumerateDevices(std::vector<PadDevice>& out) override {
    std::lock_guard lock(slots_mutex_);
    out.clear();
    for (const auto& slot : slots_) {
      if (slot.gamepad) {
        out.push_back(slot.device);
      }
    }
  }

  Result<PadState> GetDeviceState(PadDeviceID id) override {
    const auto pad = FindGamepad(id);
    if (!pad) {
      return std::unexpected(NotConnected());
    }
    try {
      return ReadPad(pad.GetCurrentReading());
    } catch (const winrt::hresult_error&) {
      return std::unexpected(NotConnected());
    }
  }

  Result<PadCapabilities> GetDeviceCapabilities(PadDeviceID id) override {
    const auto pad = FindGamepad(id);
    if (!pad) {
      return std::unexpected(NotConnected());
    }
    PadCapabilities caps;
    try {
      caps.flags = pad.IsWireless() ? kWirelessCapability : 0;
    } catch (const winrt::hresult_error&) {
      return std::unexpected(NotConnected());
    }
    for (const auto& button : kButtons) {
      caps.supported.buttons |= button.second;
    }
    caps.supported.left_trigger = std::numeric_limits<u8>::max();
    caps.supported.right_trigger = std::numeric_limits<u8>::max();
    caps.supported.thumb_lx = kStickCapabilityMask;
    caps.supported.thumb_ly = kStickCapabilityMask;
    caps.supported.thumb_rx = kStickCapabilityMask;
    caps.supported.thumb_ry = kStickCapabilityMask;
    caps.motors.left_motor = std::numeric_limits<u16>::max();
    caps.motors.right_motor = std::numeric_limits<u16>::max();
    return caps;
  }

  Result<void> SetDeviceVibration(PadDeviceID id, const PadVibration& vibration) override {
    const auto pad = FindGamepad(id);
    if (!pad) {
      return std::unexpected(NotConnected());
    }
    constexpr double kMax = std::numeric_limits<u16>::max();
    try {
      pad.Vibration(GamepadVibration{vibration.left_motor / kMax, vibration.right_motor / kMax,
                                     0.0, 0.0});
      return Ok();
    } catch (const winrt::hresult_error& error) {
      if (error.code() == HRESULT_FROM_WIN32(ERROR_DEVICE_NOT_CONNECTED)) {
        return std::unexpected(NotConnected());
      }
      return Err(ErrorCategory::kPlatform,
                 std::format("gamepad vibration failed (0x{:08X})",
                             static_cast<u32>(error.code().value)));
    }
  }

 private:
  Gamepad FindGamepad(PadDeviceID id) {
    std::lock_guard lock(slots_mutex_);
    for (const auto& slot : slots_) {
      if (slot.gamepad && slot.device.id == id) {
        return slot.gamepad;
      }
    }
    return nullptr;
  }

  void Poll(std::stop_token stop) {
    try {
      winrt::init_apartment(winrt::apartment_type::multi_threaded);
    } catch (const winrt::hresult_error& error) {
      REXHID_WARN("Xbox gamepad hotplug initialization failed (0x{:08X})",
                  static_cast<u32>(error.code().value));
      return;
    }
    // No event tokens retain this driver after shutdown. Reads use the agile native Gamepad
    // objects directly, independent of the hotplug snapshot interval.
    std::condition_variable_any wake;
    std::mutex wait_mutex;
    std::unique_lock lock(wait_mutex);
    while (!stop.stop_requested()) {
      wake.wait_for(lock, stop, kHotplugInterval, [] { return false; });
      if (stop.stop_requested()) {
        break;
      }
      try {
        RefreshDevices();
      } catch (const winrt::hresult_error&) {
        // Keep the last snapshot if the controller list changes while it is being read.
      }
    }
    winrt::uninit_apartment();
  }

  void RefreshDevices() {
    std::vector<Gamepad> current;
    for (const auto& pad : Gamepad::Gamepads()) {
      current.push_back(pad);
    }
    bool changed = false;
    std::lock_guard lock(slots_mutex_);
    for (auto& slot : slots_) {
      if (slot.gamepad && std::ranges::find(current, slot.gamepad) == current.end()) {
        slot.gamepad = nullptr;
        changed = true;
      }
    }
    std::vector<NewPad> arriving;
    for (const auto& pad : current) {
      if (std::ranges::none_of(slots_, [&](const PadSlot& slot) { return slot.gamepad == pad; })) {
        arriving.push_back(DescribePad(pad));
      }
    }
    const auto assign = [&](PadSlot& slot, NewPad& incoming) {
      const auto user = static_cast<i32>(&slot - slots_.data());
      slot.gamepad = std::move(incoming.gamepad);
      slot.remembered_id = std::move(incoming.non_roamable_id);
      slot.device = std::move(incoming.device);
      slot.device.id = PadDeviceID{next_device_id_++};
      slot.device.identity.xinput_slot = user;
      changed = true;
    };
    // Give reconnecting controllers their old vacant slots before assigning new ones.
    for (auto& incoming : arriving) {
      if (!incoming.non_roamable_id.empty()) {
        const auto slot = std::ranges::find_if(slots_, [&](const PadSlot& candidate) {
          return !candidate.gamepad && candidate.remembered_id == incoming.non_roamable_id;
        });
        if (slot != slots_.end()) {
          assign(*slot, incoming);
        }
      }
    }
    for (auto& incoming : arriving) {
      if (incoming.gamepad) {
        const auto slot = std::ranges::find_if(slots_, [](const PadSlot& pad) { return !pad.gamepad; });
        if (slot == slots_.end()) {
          break;
        }
        assign(*slot, incoming);
      }
    }
    if (changed) {
      ++revision_;
    }
  }

  std::mutex slots_mutex_;
  std::array<PadSlot, IInputSystem::kMaxUsers> slots_;
  std::atomic<u64> revision_{1};
  u64 next_device_id_ = 1;
  std::jthread poll_;
};

std::unique_ptr<IDriver> CreateUwpInput() {
  return std::make_unique<UwpInputDriver>();
}

constexpr DriverRegistration kDriver{DriverType::kInput, "uwp", {}, &CreateUwpInput};

}  // namespace

class UwpInputProvider final : public IModule, public IDriverModule {
 public:
  REX_MODULE_SERVES(::rex::IDriverModule)

  std::string_view GetName() const override { return "rexhid-uwp"; }
  Result<void> Connect(IInterfaceFactory&) override {
    rex::memory::SetTagName(kHID, "HID");
    return Ok();
  }
  void Disconnect() override {}
  Result<void> Init() override { return Ok(); }
  void Shutdown() override {}
  IInterface* QueryInterface(std::string_view name, u32 version) override {
    return FindModuleInterface<IDriverModule>(*this, name, version);
  }
  std::span<const DriverRegistration> GetDrivers() const override { return {&kDriver, 1}; }
};

}  // namespace rex::hid::uwp

REX_DECLARE_MODULE(rex::hid::uwp::UwpInputProvider)
