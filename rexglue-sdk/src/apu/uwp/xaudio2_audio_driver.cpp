#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <climits>
#include <format>
#include <utility>

#include <windows.h>
#include <objbase.h>
#include <mmreg.h>
#include <xaudio2.h>

#include <rex/apu/audio_driver.h>
#include <rex/driver_module.h>
#include <rex/logging/log_category.h>
#include <rex/platform/perf.h>

namespace rex::apu::uwp {

namespace {

constexpr DWORD kStereoMask = 0x03;  // Front left and front right.
constexpr DWORD kSurroundMask = 0x3F;  // Front left/right/center, LFE, back left/right.
constexpr GUID kFloatWaveSubtype{
    WAVE_FORMAT_IEEE_FLOAT, 0, 0x0010, {0x80, 0, 0, 0xAA, 0, 0x38, 0x9B, 0x71}};

class XAudio2AudioDriver final : public IAudioDriver,
                                 private IXAudio2EngineCallback,
                                 private IXAudio2VoiceCallback {
 public:
  ~XAudio2AudioDriver() override { CloseDevice(); }

  std::string_view GetName() const override { return "xaudio2"; }
  Result<void> Initialize(IDriverContext&) override { return Ok(); }
  void Shutdown() override { CloseDevice(); }

  Result<u32> OpenDevice(u32 channels, AudioFill fill) override;
  void CloseDevice() override;
  bool IsDeviceLost() const override { return FAILED(device_error_.load()); }

 private:
  using Clock = std::chrono::steady_clock;
  using Buffer = std::array<f32, kAudioFrameSamples>;

  HRESULT Submit(Buffer& buffer);
  Result<u32> OpenFailed(std::string_view operation, HRESULT result);

  void STDMETHODCALLTYPE OnBufferEnd(void* context) noexcept override;
  void STDMETHODCALLTYPE OnCriticalError(HRESULT result) noexcept override { device_error_ = result; }
  void STDMETHODCALLTYPE OnVoiceError(void*, HRESULT result) noexcept override { device_error_ = result; }
  void STDMETHODCALLTYPE OnBufferStart(void*) noexcept override {}
  void STDMETHODCALLTYPE OnLoopEnd(void*) noexcept override {}
  void STDMETHODCALLTYPE OnProcessingPassEnd() noexcept override {}
  void STDMETHODCALLTYPE OnProcessingPassStart() noexcept override {}
  void STDMETHODCALLTYPE OnStreamEnd() noexcept override {}
  void STDMETHODCALLTYPE OnVoiceProcessingPassEnd() noexcept override {}
  void STDMETHODCALLTYPE OnVoiceProcessingPassStart(UINT32) noexcept override {}

  CO_MTA_USAGE_COOKIE mta_cookie_ = nullptr;
  IXAudio2* engine_ = nullptr;
  IXAudio2MasteringVoice* output_ = nullptr;
  IXAudio2SourceVoice* source_ = nullptr;
  bool registered_ = false;
  std::atomic<bool> active_{false};
  std::atomic<HRESULT> device_error_{S_OK};
  u32 channels_ = 0;
  AudioFill fill_;
  // Three 256-sample blocks cover a 10 ms engine pass at 48 kHz. OnBufferEnd
  // returns a block to the callback only after XAudio2 has finished reading it.
  std::array<Buffer, 3> buffers_{};
  Clock::time_point last_callback_{};
  u64 max_callback_gap_us_ = 0;
};

Result<u32> XAudio2AudioDriver::OpenDevice(u32 channels, AudioFill fill) {
  CloseDevice();
  if ((channels != 2 && channels != kAudioFrameChannels) || !fill) {
    return Err<u32>(ErrorCategory::kConfig, "XAudio2 requires a stereo or 5.1 audio fill");
  }

  // Devices may be reopened or closed by the audio monitor thread. The MTA
  // usage cookie keeps COM alive across those threads for the engine lifetime.
  HRESULT result = CoIncrementMTAUsage(&mta_cookie_);
  if (FAILED(result)) return OpenFailed("CoIncrementMTAUsage", result);
  result = XAudio2Create(&engine_);
  if (FAILED(result)) return OpenFailed("XAudio2Create", result);
  result = engine_->RegisterForCallbacks(this);
  if (FAILED(result)) return OpenFailed("RegisterForCallbacks", result);
  registered_ = true;
  result = engine_->CreateMasteringVoice(&output_);
  if (FAILED(result)) return OpenFailed("CreateMasteringVoice", result);

  XAUDIO2_VOICE_DETAILS details{};
  output_->GetVoiceDetails(&details);
  channels_ = details.InputChannels <= 2 ? 2 : channels;
  fill_ = std::move(fill);

  WAVEFORMATEXTENSIBLE format{};
  format.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
  format.Format.nChannels = static_cast<WORD>(channels_);
  format.Format.nSamplesPerSec = kAudioSampleRate;
  format.Format.nBlockAlign = static_cast<WORD>(channels_ * sizeof(f32));
  format.Format.nAvgBytesPerSec = kAudioSampleRate * format.Format.nBlockAlign;
  format.Format.wBitsPerSample = sizeof(f32) * CHAR_BIT;
  format.Format.cbSize = sizeof(format) - sizeof(format.Format);
  format.Samples.wValidBitsPerSample = format.Format.wBitsPerSample;
  format.dwChannelMask = channels_ == 2 ? kStereoMask : kSurroundMask;
  format.SubFormat = kFloatWaveSubtype;
  result = engine_->CreateSourceVoice(&source_, &format.Format, XAUDIO2_VOICE_NOPITCH, 1.0f, this);
  if (FAILED(result)) return OpenFailed("CreateSourceVoice", result);

  // Prime with silence so only the device thread calls the mixer.
  for (auto& buffer : buffers_) {
    buffer.fill(0.0f);
    result = Submit(buffer);
    if (FAILED(result)) return OpenFailed("SubmitSourceBuffer", result);
  }
  active_.store(true, std::memory_order_release);
  result = source_->Start();
  if (FAILED(result)) return OpenFailed("Start source voice", result);
  return channels_;
}

void XAudio2AudioDriver::CloseDevice() {
  active_.store(false, std::memory_order_release);
  if (engine_) {
    engine_->StopEngine();
    if (registered_) {
      engine_->UnregisterForCallbacks(this);
      registered_ = false;
    }
    if (source_) {
      source_->DestroyVoice();
      source_ = nullptr;
      // DestroyVoice waits for the last callback before its buffers can be reused.
      REXAPU_INFO("Audio device largest callback gap {:.1f} ms", max_callback_gap_us_ / 1000.0);
    }
    if (output_) {
      output_->DestroyVoice();
      output_ = nullptr;
    }
    engine_->Release();
    engine_ = nullptr;
  }
  if (mta_cookie_) {
    CoDecrementMTAUsage(mta_cookie_);
    mta_cookie_ = nullptr;
  }
  const HRESULT error = device_error_.exchange(S_OK);
  if (FAILED(error)) REXAPU_WARN("XAudio2 device error 0x{:08X}", static_cast<u32>(error));
  channels_ = 0;
  fill_ = nullptr;
  last_callback_ = {};
  max_callback_gap_us_ = 0;
}

HRESULT XAudio2AudioDriver::Submit(Buffer& buffer) {
  XAUDIO2_BUFFER playback{};
  playback.AudioBytes = static_cast<UINT32>(kAudioChannelSamples * channels_ * sizeof(f32));
  playback.pAudioData = reinterpret_cast<const BYTE*>(buffer.data());
  playback.pContext = &buffer;
  return source_->SubmitSourceBuffer(&playback);
}

Result<u32> XAudio2AudioDriver::OpenFailed(std::string_view operation, HRESULT result) {
  CloseDevice();
  return Err<u32>(ErrorCategory::kPlatform,
                  std::format("{} failed (HRESULT 0x{:08X})", operation, static_cast<u32>(result)));
}

void XAudio2AudioDriver::OnBufferEnd(void* context) noexcept {
  if (!active_.load(std::memory_order_acquire) || IsDeviceLost()) return;
  const auto now = Clock::now();
  if (last_callback_ != Clock::time_point{}) {
    const auto gap = std::chrono::duration_cast<std::chrono::microseconds>(now - last_callback_);
    max_callback_gap_us_ = std::max(max_callback_gap_us_, static_cast<u64>(gap.count()));
  }
  last_callback_ = now;
  auto& buffer = *static_cast<Buffer*>(context);
  try {
    fill_(std::span(buffer.data(), kAudioChannelSamples * channels_), channels_);
  } catch (...) {
    device_error_ = E_FAIL;
    return;
  }
  if (active_.load(std::memory_order_acquire)) {
    const HRESULT result = Submit(buffer);
    if (FAILED(result)) device_error_ = result;
  }
}

std::unique_ptr<IDriver> CreateDriver() {
  return std::make_unique<XAudio2AudioDriver>();
}

constexpr std::array<DriverRegistration, 1> kDrivers = {
    DriverRegistration{DriverType::kAudio, "xaudio2", {}, &CreateDriver}};

}  // namespace

class XAudio2AudioProvider final : public IModule, public IDriverModule {
 public:
  REX_MODULE_SERVES(::rex::IDriverModule)

  std::string_view GetName() const override { return "rexapu-xaudio2"; }
  Result<void> Connect(IInterfaceFactory&) override {
    rex::memory::SetTagName(kAPU, "APU");
    for (const char* name : {"audio_frame_latency_us", "buffer_queue_depth"}) {
      if (auto counter = rex::platform::RegisterCounter(name); !counter) {
        REXAPU_WARN("{}", counter.error().message);
      }
    }
    return Ok();
  }
  void Disconnect() override {}
  Result<void> Init() override { return Ok(); }
  void Shutdown() override {}
  IInterface* QueryInterface(std::string_view name, u32 version) override {
    return FindModuleInterface<IDriverModule>(*this, name, version);
  }
  std::span<const DriverRegistration> GetDrivers() const override { return kDrivers; }
};

}  // namespace rex::apu::uwp

REX_DECLARE_MODULE(rex::apu::uwp::XAudio2AudioProvider)
