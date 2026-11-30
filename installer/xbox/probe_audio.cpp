#include "probe_audio.h"

#include <cmath>
#include <numbers>

ProbeAudio::ProbeAudio() {
  constexpr DWORD sample_rate = 48000;
  constexpr double peak_amplitude = 1024.0;
  for (std::size_t i = 0; i < samples_.size(); ++i) {
    const double phase = 2.0 * std::numbers::pi * static_cast<double>(i) /
                         static_cast<double>(samples_.size());
    samples_[i] = static_cast<std::int16_t>(std::lround(peak_amplitude * std::sin(phase)));
  }

  winrt::check_hresult(XAudio2Create(engine_.put()));
  engine_->StopEngine();

  IXAudio2MasteringVoice* mastering_voice = nullptr;
  const HRESULT mastering_result = engine_->CreateMasteringVoice(&mastering_voice);
  mastering_voice_.reset(mastering_voice);
  winrt::check_hresult(mastering_result);

  WAVEFORMATEX format{};
  format.wFormatTag = WAVE_FORMAT_PCM;
  format.nChannels = 1;
  format.nSamplesPerSec = sample_rate;
  format.nBlockAlign = sizeof(samples_[0]);
  format.nAvgBytesPerSec = sample_rate * format.nBlockAlign;
  format.wBitsPerSample = 16;
  IXAudio2SourceVoice* source_voice = nullptr;
  const HRESULT source_result = engine_->CreateSourceVoice(&source_voice, &format);
  source_voice_.reset(source_voice);
  winrt::check_hresult(source_result);

  XAUDIO2_BUFFER loop{};
  loop.AudioBytes = static_cast<UINT32>(samples_.size() * sizeof(samples_[0]));
  loop.pAudioData = reinterpret_cast<const BYTE*>(samples_.data());
  loop.LoopCount = XAUDIO2_LOOP_INFINITE;
  winrt::check_hresult(source_voice_->SubmitSourceBuffer(&loop));
  winrt::check_hresult(source_voice_->Start());
}

void ProbeAudio::Start() {
  winrt::check_hresult(engine_->StartEngine());
}

void ProbeAudio::Stop() noexcept {
  engine_->StopEngine();
}

std::uint64_t ProbeAudio::SamplesPlayed() const noexcept {
  XAUDIO2_VOICE_STATE state{};
  source_voice_->GetState(&state);
  return state.SamplesPlayed;
}
