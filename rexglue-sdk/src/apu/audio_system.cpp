#include "apu/audio_system.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

#include <rex/apu/audio_driver.h>
#include <rex/logging/log_category.h>
#if REX_PLATFORM_ANDROID
#include <rex/platform/perf.h>
#endif
#include <rex/utility.h>

#include "apu/mix.h"

namespace rex::apu {

namespace {

using Clock = std::chrono::steady_clock;

constexpr auto kPeriod = std::chrono::nanoseconds(1'000'000'000LL * rex::apu::kAudioChannelSamples /
                                                  rex::apu::kAudioSampleRate);
constexpr u32 kReopenPeriods = 188;
constexpr auto kDeviceWatch = std::chrono::milliseconds(20);

struct QueuedFrame {
  std::array<f32, rex::apu::kAudioFrameSamples> samples;
  Clock::time_point submitted;
};

struct Slot {
  bool open = false;
  u32 generation = 0;
  // The setting permits 4..64 frames. Own the maximum for the stream lifetime.
  std::array<QueuedFrame, 64> queue;
  u32 head = 0;
  u32 count = 0;
  bool has_submitted = false;
  MoveOnlyFunction<void()> on_frame_played;
};

struct MixSlot {
  u32 generation = 0;
  StreamGuard guard;
};

}  // namespace

struct AudioSystem::State {
  rex::apu::IAudioDriver* driver = nullptr;
  std::atomic<bool> focused{true};

  mutable std::mutex mutex;
  std::array<Slot, kMaxStreams> slots;
  u32 next_generation = 1;
  u64 submitted_frames = 0;
  u64 starved_frames = 0;
  u64 reported_starved_frames = 0;
  Clock::time_point next_report{};
#if REX_PLATFORM_ANDROID
  std::optional<platform::CounterID> low_queue_counter;
#endif

  std::thread thread;
  std::mutex wake_mutex;
  std::condition_variable wake;
  bool stop = false;

  std::atomic<u32> channels{2};
  std::atomic<u64> underruns{0};
  std::atomic<u32> latency_us{0};

  std::mutex mix_mutex;
  bool active = true;
  std::array<f32, rex::apu::kAudioFrameSamples> planar{};
  std::array<f32, rex::apu::kAudioFrameSamples> out{};
  u32 out_samples = 0;
  u32 out_pos = 0;
  u32 out_channels = 0;
  bool pad = false;
  MoveOnlyFunction<void(u32)> mix_period;

  std::array<MixSlot, kMaxStreams> mix_slots;
  f32 master_applied = 1.0f;
  bool device_open = false;
  bool reopen_failed = false;
  u32 reopen_wait = 0;
  u64 latency_sum_us = 0;
  u64 latency_count = 0;
  Clock::time_point latency_window = Clock::now();
};

rex::apu::AudioSettings::AudioSettings() : SettingOwner("apu") {}

AudioSystem::AudioSystem() : state_(std::make_unique<State>()) {
#if REX_PLATFORM_ANDROID
  if (auto counter = platform::RegisterCounter("android_audio_low_queue_us",
                                                platform::CounterType::kGauge)) {
    state_->low_queue_counter = *counter;
    platform::SetCounter(*counter, 0);
  } else {
    REXAPU_WARN("Audio queue pressure counter unavailable: {}", counter.error().message);
  }
#endif
}

AudioSystem::~AudioSystem() {
  Stop();
}

void AudioSystem::SetActive(bool active) {
  std::lock_guard lock(state_->mix_mutex);
  state_->active = active;
#if REX_PLATFORM_ANDROID
  if (!active && state_->low_queue_counter) {
    platform::SetCounter(*state_->low_queue_counter, 0);
  }
#endif
#if !REX_PLATFORM_IOS
  if (active) state_->out_pos = state_->out_samples;
#endif
  // On iOS the mix cursor stays at the first unread sample while inactive.
  // Keep the tail so the next CoreAudio pull resumes at that sample.
}

void AudioSystem::SetFocused(bool focused) {
  state_->focused = focused;
}

Result<rex::apu::AudioStreamID> AudioSystem::OpenStream(MoveOnlyFunction<void()> on_frame_played) {
  std::lock_guard lock(state_->mutex);
  for (u32 i = 0; i < kMaxStreams; ++i) {
    Slot& slot = state_->slots[i];
    if (slot.open) {
      continue;
    }
    slot.open = true;
    slot.generation = state_->next_generation++;
    slot.head = 0;
    slot.count = 0;
    slot.has_submitted = false;
    slot.on_frame_played = std::move(on_frame_played);
    return rex::apu::AudioStreamID(i + 1);
  }
  return Err<rex::apu::AudioStreamID>(ErrorCategory::kRuntime, "all audio streams are open");
}

void AudioSystem::CloseStream(rex::apu::AudioStreamID stream) {
  const u32 index = static_cast<u32>(stream);
  if (index == 0 || index > kMaxStreams) {
    return;
  }
  std::lock_guard lock(state_->mutex);
  Slot& slot = state_->slots[index - 1];
  slot.open = false;
  slot.head = 0;
  slot.count = 0;
  slot.has_submitted = false;
  slot.on_frame_played = nullptr;
}

Result<void> AudioSystem::Submit(rex::apu::AudioStreamID stream, rex::apu::AudioFrame frame) {
  const u32 index = static_cast<u32>(stream);
  if (index == 0 || index > kMaxStreams) {
    return Err(ErrorCategory::kNotFound, "unknown audio stream");
  }
  u64 report_starved = 0;
  {
    std::lock_guard lock(state_->mutex);
    Slot& slot = state_->slots[index - 1];
    if (!slot.open) {
      return Err(ErrorCategory::kNotFound, "unknown audio stream");
    }
    if (slot.count >= settings_.max_queued_frames.Get() || slot.count == slot.queue.size()) {
      return Err(ErrorCategory::kRuntime, "audio stream queue is full");
    }
    QueuedFrame& queued = slot.queue[(slot.head + slot.count) % slot.queue.size()];
    std::ranges::copy(frame, queued.samples.begin());
    queued.submitted = Clock::now();
    ++slot.count;
    slot.has_submitted = true;
    ++state_->submitted_frames;
    // Capture diagnostics under the lock, but report from the producer after releasing it.
    if (state_->starved_frames != state_->reported_starved_frames &&
        queued.submitted >= state_->next_report) {
      report_starved = state_->starved_frames;
      state_->reported_starved_frames = report_starved;
      state_->next_report = queued.submitted + std::chrono::seconds(5);
    }
  }
  if (report_starved) {
    REXAPU_WARN("Audio starvation: {} missing frame(s) ({:.1f} ms)", report_starved,
                report_starved * (1000.0 * kAudioChannelSamples / kAudioSampleRate));
  }
  return Ok();
}

u32 AudioSystem::GetOutputChannels() const {
  return state_->channels.load();
}

rex::apu::AudioStats AudioSystem::GetStats() const {
  rex::apu::AudioStats stats;
  {
    std::lock_guard lock(state_->mutex);
    for (const Slot& slot : state_->slots) {
      if (!slot.open) {
        continue;
      }
      ++stats.open_streams;
      stats.queued_frames += slot.count;
    }
  }
  stats.underruns = state_->underruns.load();
  stats.latency_us = state_->latency_us.load();
  return stats;
}

Result<void> AudioSystem::Start(rex::apu::IAudioDriver* device) {
  State& s = *state_;
  if (s.thread.joinable()) {
    return Err(ErrorCategory::kRuntime, "audio system already started");
  }
  s.driver = device;
  s.stop = false;
  s.device_open = false;
  s.reopen_wait = 0;
  s.reopen_failed = false;
  s.channels = 2;
  s.out_samples = 0;
  s.out_pos = 0;
  s.out_channels = 0;
#if REX_PLATFORM_ANDROID
  if (s.low_queue_counter) {
    platform::SetCounter(*s.low_queue_counter, 0);
  }
#endif

  s.mix_period = [this](u32 out_channels) {
    State& s = *state_;
    std::array<bool, kMaxStreams> have{};
    std::array<QueuedFrame, kMaxStreams> taken;
    std::array<u32, kMaxStreams> generations{};
    {
      std::lock_guard lock(s.mutex);
      const auto now = Clock::now();
#if REX_PLATFORM_ANDROID
      bool low_queue = false;
#endif
      for (u32 i = 0; i < kMaxStreams; ++i) {
        Slot& slot = s.slots[i];
        if (!slot.open) {
          continue;
        }
        generations[i] = slot.generation;
#if REX_PLATFORM_ANDROID
        low_queue |= slot.has_submitted && slot.count <= 2;
#endif
        if (slot.count == 0) {
          s.underruns.fetch_add(1);
          if (slot.has_submitted) {
            ++s.starved_frames;
          }
          s.pad = true;
          continue;
        }
        taken[i] = slot.queue[slot.head];
        slot.head = (slot.head + 1) % slot.queue.size();
        --slot.count;
        have[i] = true;
        s.latency_sum_us += static_cast<u64>(
            std::chrono::duration_cast<std::chrono::microseconds>(now - taken[i].submitted)
                .count());
        ++s.latency_count;
        if (slot.on_frame_played) {
          slot.on_frame_played();
        }
      }
#if REX_PLATFORM_ANDROID
      // A previously running stream has at most two periods queued. Publish
      // the observation without changing the mixer, queue depth or callback.
      if (low_queue && s.low_queue_counter) {
        platform::SetCounter(*s.low_queue_counter,
                             std::chrono::duration_cast<std::chrono::microseconds>(
                                 now.time_since_epoch()).count());
      }
#endif
      if (now - s.latency_window >= std::chrono::seconds(1)) {
        s.latency_us = s.latency_count ? static_cast<u32>(s.latency_sum_us / s.latency_count) : 0;
        s.latency_sum_us = 0;
        s.latency_count = 0;
        s.latency_window = now;
      }
    }

    const f64 limit = settings_.peak_limit.Get();
    s.planar.fill(0.0f);
    for (u32 i = 0; i < kMaxStreams; ++i) {
      MixSlot& slot = s.mix_slots[i];
      if (generations[i] == 0) {
        slot = MixSlot{};
        continue;
      }
      if (slot.generation != generations[i]) {
        slot = MixSlot{};
        slot.generation = generations[i];
      }
      if (!have[i]) {
        continue;
      }
      slot.guard.Apply(taken[i].samples, limit);
      for (u32 k = 0; k < rex::apu::kAudioFrameSamples; ++k) {
        s.planar[k] += taken[i].samples[k];
      }
    }

    const bool muted =
        settings_.mute.Get() || (settings_.mute_unfocused.Get() && !s.focused.load());
    const f32 master_target = muted ? 0.0f : static_cast<f32>(settings_.gain.Get());
    f32 constant_gain = master_target;
    if (s.master_applied != master_target) {
      RampGain(s.planar.data(), rex::apu::kAudioChannelSamples, s.master_applied, master_target);
      constant_gain = 1.0f;
    }
    s.master_applied = master_target;

    if (out_channels == rex::apu::kAudioFrameChannels) {
      const SurroundWeights weights{static_cast<f32>(settings_.center.Get()),
                                    static_cast<f32>(settings_.surround.Get()),
                                    static_cast<f32>(settings_.lfe.Get())};
      MixSurround(s.out.data(), s.planar.data(), rex::apu::kAudioChannelSamples, weights,
                  constant_gain);
    } else {
      MixStereo(s.out.data(), s.planar.data(), rex::apu::kAudioChannelSamples, StereoWeights{},
                constant_gain);
    }
    s.out_channels = out_channels;
    s.out_samples = out_channels * rex::apu::kAudioChannelSamples;
    s.out_pos = 0;
  };

  auto make_fill = [this] {
    return rex::apu::AudioFill([this](std::span<f32> samples, u32 channels) {
      State& s = *state_;
      std::lock_guard lock(s.mix_mutex);
      if (!s.active) {
        std::fill(samples.begin(), samples.end(), 0.0f);
        return;
      }
      s.pad = false;
      size_t done = 0;
      while (done < samples.size()) {
        if (s.out_pos >= s.out_samples || s.out_channels != channels) {
          s.mix_period(channels);
        }
        const size_t count = std::min<size_t>(samples.size() - done, s.out_samples - s.out_pos);
        std::copy_n(s.out.data() + s.out_pos, count, samples.data() + done);
        done += count;
        s.out_pos += static_cast<u32>(count);
      }
    });
  };

  if (s.driver) {
    if (auto opened = s.driver->OpenDevice(rex::apu::kAudioFrameChannels, make_fill())) {
      s.channels = *opened;
      s.device_open = true;
    } else {
      REXAPU_WARN("the audio device did not open, {}", opened.error().message);
      s.reopen_failed = true;
    }
  }
  s.thread = std::thread([this, make_fill] {
    State& s = *state_;
    auto next = Clock::now() + kPeriod;
    for (;;) {
      const bool pulled = s.driver && s.device_open;
      {
        std::unique_lock lock(s.wake_mutex);
        if (s.wake.wait_until(lock, pulled ? Clock::now() + kDeviceWatch : next,
                              [&] { return s.stop; })) {
          break;
        }
      }
      if (pulled) {
        if (s.driver->IsDeviceLost()) {
          REXAPU_WARN("the audio device was lost");
          s.driver->CloseDevice();
          s.device_open = false;
          s.channels = 2;
          s.reopen_wait = kReopenPeriods;
          next = Clock::now() + kPeriod;
        }
      } else {
        next += kPeriod;
        if (next < Clock::now()) {
          next = Clock::now() + kPeriod;
        }
        {
          std::lock_guard lock(s.mix_mutex);
          if (s.active) s.mix_period(s.channels.load());
        }
        if (s.driver) {
          if (s.reopen_wait > 0) {
            --s.reopen_wait;
          } else if (auto opened =
                         s.driver->OpenDevice(rex::apu::kAudioFrameChannels, make_fill())) {
            s.channels = *opened;
            s.device_open = true;
            if (s.reopen_failed) {
              REXAPU_INFO("the audio device opened");
            }
            s.reopen_failed = false;
          } else {
            if (!s.reopen_failed) {
              REXAPU_WARN("the audio device did not reopen, {}", opened.error().message);
            } else {
              REXAPU_DEBUG("the audio device still did not reopen, {}", opened.error().message);
            }
            s.reopen_failed = true;
            s.reopen_wait = kReopenPeriods;
          }
        }
      }
    }
    if (s.driver && s.device_open) {
      s.driver->CloseDevice();
      s.device_open = false;
    }
  });
  return Ok();
}

void AudioSystem::Stop() {
  if (!state_->thread.joinable()) {
    return;
  }
  {
    std::lock_guard lock(state_->wake_mutex);
    state_->stop = true;
  }
  state_->wake.notify_all();
  state_->thread.join();
#if REX_PLATFORM_ANDROID
  if (state_->low_queue_counter) {
    platform::SetCounter(*state_->low_queue_counter, 0);
  }
#endif
  state_->driver = nullptr;
  state_->channels = 2;
  u64 submitted;
  u64 starved;
  {
    std::lock_guard lock(state_->mutex);
    submitted = state_->submitted_frames;
    starved = state_->starved_frames;
  }
  REXAPU_INFO("Audio queue totals: {} submitted, {} starved frame(s)", submitted, starved);
}

}  // namespace rex::apu
