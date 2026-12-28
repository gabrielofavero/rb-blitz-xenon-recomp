#include "apu/sdl3/sdl3_audio_driver.h"

#include <algorithm>
#include <array>
#include <format>

#include <SDL3/SDL.h>

#include <rex/apu/audio_driver.h>
#include <rex/logging/log_category.h>
#include <rex/platform/perf.h>
#include <rex/driver.h>
#include <rex/driver_context.h>
#include <rex/driver_registration.h>

namespace rex::apu::sdl3 {

namespace {

std::unique_ptr<IDriver> CreateDriver() {
  return std::make_unique<SDL3AudioDriver>();
}

void SDLCALL OnPull(void* userdata, SDL_AudioStream* stream, int additional_amount, int) {
  static_cast<SDL3AudioDriver*>(userdata)->Pull(stream, additional_amount);
}

constexpr std::array<DriverRegistration, 1> kDrivers = {
    DriverRegistration{DriverType::kAudio, "sdl3", {}, &CreateDriver}};

}  // namespace

std::string_view SDL3AudioDriver::GetName() const {
  return "sdl3";
}

Result<void> SDL3AudioDriver::Initialize(IDriverContext& context) {
  context_ = &context;
  Result<void> result = Ok();
  const Result<void> ran = context.RunOnUIThread([&result] {
    SDL_SetHint(SDL_HINT_AUDIO_CATEGORY, "playback");
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
      result = Err(ErrorCategory::kPlatform,
                   std::format("SDL_InitSubSystem(SDL_INIT_AUDIO) failed: {}", SDL_GetError()));
    }
  });
  if (!ran) {
    return ran;
  }
  return result;
}

void SDL3AudioDriver::Shutdown() {
  CloseDevice();
  if (context_) {
    if (const auto quit = context_->RunOnUIThread([] { SDL_QuitSubSystem(SDL_INIT_AUDIO); });
        !quit) {
      REXAPU_WARN("SDL audio was not stopped, {}", quit.error().message);
    }
    context_ = nullptr;
  }
}

Result<u32> SDL3AudioDriver::OpenDevice(u32 channels, AudioFill fill) {
  CloseDevice();
  fill_ = std::move(fill);
  SDL_AudioSpec spec = {};
  spec.freq = static_cast<int>(kAudioSampleRate);
  spec.format = SDL_AUDIO_F32;
  spec.channels = static_cast<int>(channels);
  channels_ = channels;
  stream_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, &OnPull, this);
  if (!stream_) {
    channels_ = 0;
    return Err<u32>(ErrorCategory::kPlatform,
                    std::format("SDL_OpenAudioDeviceStream() failed: {}", SDL_GetError()));
  }
  SDL_AudioSpec device = {};
  if (SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(stream_), &device, nullptr) &&
      device.channels <= 2 && channels > 2) {
    SDL_DestroyAudioStream(stream_);
    spec.channels = 2;
    channels_ = 2;
    stream_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, &OnPull, this);
    if (!stream_) {
      channels_ = 0;
      return Err<u32>(ErrorCategory::kPlatform,
                      std::format("SDL_OpenAudioDeviceStream() stereo failed: {}", SDL_GetError()));
    }
  }
  if (!SDL_ResumeAudioStreamDevice(stream_)) {
    const std::string why = SDL_GetError();
    CloseDevice();
    return Err<u32>(ErrorCategory::kPlatform,
                    std::format("SDL_ResumeAudioStreamDevice() failed: {}", why));
  }
  return channels_;
}

void SDL3AudioDriver::CloseDevice() {
  if (stream_) {
    SDL_DestroyAudioStream(stream_);
    stream_ = nullptr;
    // DestroyAudioStream waits for callbacks; these counters are now quiescent.
    REXAPU_INFO("Audio device largest callback gap {:.1f} ms", max_callback_gap_us_ / 1000.0);
  }
  last_callback_ = {};
  max_callback_gap_us_ = 0;
  channels_ = 0;
  fill_ = nullptr;
}

bool SDL3AudioDriver::IsDeviceLost() const {
  return stream_ && SDL_GetAudioStreamDevice(stream_) == 0;
}

void SDL3AudioDriver::Pull(SDL_AudioStream* stream, int additional_amount) {
  if (!stream || !fill_ || channels_ == 0 || additional_amount <= 0) {
    return;
  }
  const auto now = std::chrono::steady_clock::now();
  if (last_callback_ != std::chrono::steady_clock::time_point{}) {
    const auto gap = std::chrono::duration_cast<std::chrono::microseconds>(now - last_callback_);
    max_callback_gap_us_ = std::max(max_callback_gap_us_, static_cast<u64>(gap.count()));
  }
  last_callback_ = now;
  const u32 samples = static_cast<u32>(additional_amount) / sizeof(f32);
  u32 remaining = samples - samples % channels_;
  const u32 capacity = static_cast<u32>(scratch_.size()) - scratch_.size() % channels_;
  while (remaining) {
    const u32 count = std::min(remaining, capacity);
    fill_(std::span<f32>(scratch_.data(), count), channels_);
    if (!SDL_PutAudioStreamData(stream, scratch_.data(), static_cast<int>(count * sizeof(f32)))) {
      break;
    }
    remaining -= count;
  }
}

std::string_view SDL3AudioProvider::GetName() const {
  return "rexapu-sdl3";
}

Result<void> SDL3AudioProvider::Connect(IInterfaceFactory&) {
  rex::memory::SetTagName(rex::apu::kAPU, "APU");
  for (const char* name : {"audio_frame_latency_us", "buffer_queue_depth"}) {
    if (auto counter = rex::platform::RegisterCounter(name); !counter) {
      REXAPU_WARN("{}", counter.error().message);
    }
  }
  return Ok();
}

void SDL3AudioProvider::Disconnect() {}

Result<void> SDL3AudioProvider::Init() {
  return Ok();
}

void SDL3AudioProvider::Shutdown() {}

std::span<const DriverRegistration> SDL3AudioProvider::GetDrivers() const {
  return kDrivers;
}

}  // namespace rex::apu::sdl3

REX_DECLARE_MODULE(rex::apu::sdl3::SDL3AudioProvider)
