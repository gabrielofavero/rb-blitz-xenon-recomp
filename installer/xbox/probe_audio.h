#pragma once

#include <windows.h>
#include <xaudio2.h>
#include <winrt/base.h>

#include <array>
#include <cstdint>
#include <memory>

class ProbeAudio {
 public:
  ProbeAudio();
  ProbeAudio(const ProbeAudio&) = delete;
  ProbeAudio& operator=(const ProbeAudio&) = delete;

  void Start();
  void Stop() noexcept;
  std::uint64_t SamplesPlayed() const noexcept;

 private:
  struct DestroyVoice {
    void operator()(IXAudio2Voice* voice) const noexcept { voice->DestroyVoice(); }
  };

  // Source playback references the PCM until the source voice is destroyed.
  std::array<std::int16_t, 120> samples_{};
  winrt::com_ptr<IXAudio2> engine_;
  std::unique_ptr<IXAudio2MasteringVoice, DestroyVoice> mastering_voice_;
  std::unique_ptr<IXAudio2SourceVoice, DestroyVoice> source_voice_;
};
