// SPDX-License-Identifier: GPL-2.0-only
#include "platform/song_load_monitor.h"
#include "platform/game_restart.h"
#include <algorithm>
#include <array>
#include <charconv>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <string_view>

#if defined(_WIN32) && !defined(RB_BLITZ_XBOX_UWP)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace rb_blitz::platform::song_load {
bool ShouldRestart(uint32_t code, bool loading) {
  // Windows fatal exception statuses and CRT abort. Ordinary application error
  // codes and a user terminating the task are not evidence of a load crash.
  const bool fatal = (code & 0xFFFF0000u) == 0xC0000000u || code == 0xE06D7363u ||
                     code == 0x80000003u || code == 0x40000015u || code == 3;
  return loading && fatal;
}

bool DeadlineExpired(uint64_t now_ms, uint64_t deadline_ms) {
  return deadline_ms != 0 && now_ms >= deadline_ms;
}

std::vector<std::string> RecoveryArguments(const std::vector<std::string>& arguments,
                                         uint32_t timeout_seconds) {
  std::vector<std::string> out;
  for (const auto& arg : arguments) {
    const auto key = std::string_view(arg).substr(0, arg.find('='));
    if (key == "--song_load_recovered" || key == "--song_load_timeout" ||
        key == "--song_load_test_stall" || key == "--no-song_load_test_stall" || key == "--song_load_test_crash" ||
        key == "--no-song_load_test_crash" || key == "--restart-bootstrap" ||
        key == "--restart-handoff" || key == "--enhancements_skip_offline_dialog" ||
        key == "--no-enhancements_skip_offline_dialog" || arg.starts_with(kFailedAttemptSwitch)) continue;
    out.push_back(arg);
  }
  // These overrides last for this recovery boot only. Discovery still runs; it
  // must rebuild a valid guest session before the main menu and its popup.
  // Keep background music arguments intact so recovery honors the user's setting.
  out.push_back("--song_load_recovered=true");
  if (timeout_seconds == 30 || timeout_seconds == 60)
    out.push_back("--song_load_timeout=" + std::to_string(timeout_seconds));
  out.push_back("--enhancements_skip_offline_dialog=true");
  return out;
}

#if defined(_WIN32) && !defined(RB_BLITZ_XBOX_UWP)
namespace {
constexpr uint64_t kMagic = 0x5242425A4C473033ull;
constexpr uint64_t kHandoffMagic = 0x5242425A4C474830ull;
constexpr DWORD kTimeoutExit = 0xE042424C;
struct SharedSong {
  std::array<char, 1024> identity{};
  std::array<char, 512> title{};
};
struct Shared {
  uint64_t magic = kMagic;
  uint32_t parent = 0;
  LONG recover_crashes = 1;
  // Low bits: 0 retired, 1 active, 2 timeout claimed. Upper bits: generation.
  alignas(8) volatile LONG64 attempt = 0;
  alignas(8) volatile LONG64 deadline = 0;
  alignas(8) volatile LONG64 timeout_ms = 0;
  SharedSong song;
};
struct Handoff {
  uint64_t magic = kHandoffMagic;
  uint64_t attempt = 0;
  DWORD replacement = 0;
  volatile LONG consumed = 0;
  SharedSong song;
};

template <size_t Size>
void CopySongField(std::array<char, Size>& field, std::string_view value) {
  field.fill(0);
  if (value.size() < Size && value.find('\0') == value.npos)
    std::copy(value.begin(), value.end(), field.begin());
}

template <size_t Size>
std::string SongField(const std::array<char, Size>& field) {
  const auto end = std::find(field.begin(), field.end(), '\0');
  return end == field.end() ? std::string{} : std::string(field.begin(), end);
}

HANDLE ParseHandle(std::string_view value) {
  uintptr_t number = 0;
  const auto [end, ec] = std::from_chars(value.data(), value.data() + value.size(), number);
  if (ec != std::errc{} || end != value.data() + value.size() || number == 0 || number == UINTPTR_MAX)
    return nullptr;
  return reinterpret_cast<HANDLE>(number);
}

uint64_t NowMilliseconds() {
  ULONGLONG ticks = 0;
  // Excludes OS sleep/hibernate. Focus changes do not rebase an active load.
  return QueryUnbiasedInterruptTime(&ticks) ? ticks / 10000 : 0;
}
std::string UtcNow() {
  SYSTEMTIME now{};
  GetSystemTime(&now);
  char text[32];
  std::snprintf(text, sizeof(text), "%04u-%02u-%02uT%02u:%02u:%02u.%03uZ",
                now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute,
                now.wSecond, now.wMilliseconds);
  return text;
}
LONG64 Read(volatile LONG64* value) { return InterlockedCompareExchange64(value, 0, 0); }
std::wstring Wide(const std::string& text) {
  const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), int(text.size()), nullptr, 0);
  std::wstring out(count, L'\0');
  if (count) MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), int(text.size()), out.data(), count);
  return out;
}
std::string Utf8(const std::filesystem::path& path) {
  const auto value = path.u8string();
  return {reinterpret_cast<const char*>(value.data()), value.size()};
}
bool Spawn(const std::filesystem::path& executable, const std::vector<std::string>& args,
           HANDLE* inherited, size_t count, PROCESS_INFORMATION* process, DWORD flags = 0) {
  auto command = Wide(BuildCommandLine(executable, args));
  STARTUPINFOEXW startup{};
  startup.StartupInfo.cb = count ? sizeof(startup) : sizeof(startup.StartupInfo);
  SIZE_T bytes = 0;
  std::vector<uint8_t> storage;
  if (count) {
    InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
    storage.resize(bytes);
    startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    if (!InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &bytes)) return false;
    if (!UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                    inherited, count * sizeof(HANDLE), nullptr, nullptr)) {
      DeleteProcThreadAttributeList(startup.lpAttributeList);
      return false;
    }
  }
  const bool ok = CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, count != 0,
      flags | CREATE_UNICODE_ENVIRONMENT | (count ? EXTENDED_STARTUPINFO_PRESENT : 0),
      nullptr, nullptr, &startup.StartupInfo, process) != FALSE;
  if (count) DeleteProcThreadAttributeList(startup.lpAttributeList);
  return ok;
}

bool SpawnWithFailedSong(const std::filesystem::path& executable, std::vector<std::string> recovery,
                         LONG64 attempt, const SharedSong& song, PROCESS_INFORMATION* replacement) {
  SECURITY_ATTRIBUTES attributes{sizeof(attributes), nullptr, TRUE};
  HANDLE mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, &attributes, PAGE_READWRITE, 0,
                                      sizeof(Handoff), nullptr);
  if (!mapping) return false;
  auto* handoff = static_cast<Handoff*>(MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Handoff)));
  bool ready = false;
  if (handoff) {
    handoff->magic = kHandoffMagic;
    handoff->attempt = static_cast<uint64_t>(attempt >> 2);
    handoff->song = song;
    recovery.push_back(std::string(kFailedAttemptSwitch) + std::to_string(reinterpret_cast<uintptr_t>(mapping)));
    if (Spawn(executable, recovery, &mapping, 1, replacement, CREATE_SUSPENDED)) {
      handoff->replacement = replacement->dwProcessId;
      ready = ResumeThread(replacement->hThread) != DWORD(-1);
      if (!ready) {
        TerminateProcess(replacement->hProcess, 1);
        WaitForSingleObject(replacement->hProcess, INFINITE);
        CloseHandle(replacement->hThread);
        CloseHandle(replacement->hProcess);
      }
    }
    UnmapViewOfFile(handoff);
  }
  CloseHandle(mapping);
  return ready;
}
}

std::optional<FailedSong> ConsumeFailedSong(const std::vector<std::string>& arguments) {
  HANDLE mapping = nullptr;
  for (std::string_view argument : arguments) {
    if (!argument.starts_with(kFailedAttemptSwitch)) continue;
    if (mapping) return std::nullopt;
    mapping = ParseHandle(argument.substr(kFailedAttemptSwitch.size()));
    if (!mapping) return std::nullopt;
  }
  if (!mapping) return std::nullopt;
  auto* handoff = static_cast<Handoff*>(MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Handoff)));
  if (!handoff) return std::nullopt;
  std::optional<FailedSong> song;
  const bool bound = handoff->magic == kHandoffMagic && handoff->attempt &&
                     handoff->replacement == GetCurrentProcessId();
  if (bound && InterlockedCompareExchange(&handoff->consumed, 1, 0) == 0) {
    FailedSong candidate{SongField(handoff->song.identity), SongField(handoff->song.title)};
    if (!candidate.identity.empty()) song = std::move(candidate);
  }
  UnmapViewOfFile(handoff);
  if (bound) CloseHandle(mapping);
  return song;
}

struct Session::Impl {
  HANDLE mapping = nullptr, process = nullptr;
  Shared* shared = nullptr;
  uint32_t pid = 0;
  uint64_t generation = 0;
  std::mutex attempt_mutex;
  ~Impl() {
    if (shared) UnmapViewOfFile(shared);
    if (mapping) CloseHandle(mapping);
    if (process) CloseHandle(process);
  }
};
Session::Session() : impl_(std::make_unique<Impl>()) {}
Session::~Session() = default;
void Session::SetLoading(bool loading, uint32_t timeout_ms, const FailedSong& song) {
  auto* state = impl_->shared;
  if (!state) return;
  std::lock_guard lock(impl_->attempt_mutex);
  auto attempt = Read(&state->attempt);
  // Completion or manual exit wins until the monitor commits its claim.
  while ((attempt & 3) == 1) {
    const auto actual = InterlockedCompareExchange64(&state->attempt, attempt & ~3LL, attempt);
    if (actual == attempt) { attempt &= ~3LL; break; }
    attempt = actual;
  }
  if (!loading || (attempt & 3) == 2) return;
  CopySongField(state->song.identity, song.identity);
  CopySongField(state->song.title, song.title);
  const auto now = NowMilliseconds();
  InterlockedExchange64(&state->deadline, timeout_ms && now ? now + timeout_ms : 0);
  InterlockedExchange64(&state->timeout_ms, timeout_ms);
  InterlockedExchange64(&state->attempt, (++impl_->generation << 2) | 1);
}
uint32_t Session::monitor_pid() const { return impl_->pid; }

bool Session::Start(const std::filesystem::path& monitor, const std::vector<std::string>& args,
                     const std::filesystem::path& log, std::string* error, bool recover_crashes) {
  if (impl_->mapping) { if (error) *error = "monitor already configured"; return false; }
  auto state = std::make_unique<Impl>();
  SECURITY_ATTRIBUTES attributes{sizeof(attributes), nullptr, TRUE};
  state->mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, &attributes, PAGE_READWRITE, 0, sizeof(Shared), nullptr);
  if (state->mapping)
    state->shared = static_cast<Shared*>(MapViewOfFile(state->mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Shared)));
  HANDLE parent = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_TERMINATE,
                              TRUE, GetCurrentProcessId());
  HANDLE ready = CreateEventW(&attributes, TRUE, FALSE, nullptr);
  if (!state->shared || !parent || !ready) {
    if (parent) CloseHandle(parent);
    if (ready) CloseHandle(ready);
    if (error) *error = "cannot create monitor handoff";
    return false;
  }
  state->shared->magic = kMagic;
  state->shared->parent = GetCurrentProcessId();
  state->shared->recover_crashes = recover_crashes ? 1 : 0;
  InterlockedExchange64(&state->shared->attempt, 0);
  InterlockedExchange64(&state->shared->deadline, 0);
  InterlockedExchange64(&state->shared->timeout_ms, 0);
  std::vector<std::string> command{
      "--parent=" + std::to_string(reinterpret_cast<uintptr_t>(parent)),
      "--state=" + std::to_string(reinterpret_cast<uintptr_t>(state->mapping)),
      "--ready=" + std::to_string(reinterpret_cast<uintptr_t>(ready)),
      "--log=" + Utf8(log), "--"};
  command.insert(command.end(), args.begin(), args.end());
  HANDLE handles[] = {parent, state->mapping, ready};
  PROCESS_INFORMATION child{};
  const bool started = Spawn(monitor, command, handles, 3, &child);
  CloseHandle(parent);
  if (!started) {
    CloseHandle(ready);
    if (error) *error = "cannot start crash monitor (Windows error " + std::to_string(GetLastError()) + ")";
    return false;
  }
  CloseHandle(child.hThread);
  HANDLE signals[] = {ready, child.hProcess};
  const DWORD wait = WaitForMultipleObjects(2, signals, FALSE, 10000);
  CloseHandle(ready);
  if (wait != WAIT_OBJECT_0) {
    // The page remains disarmed. An initializing monitor may still finish and
    // wait for this parent, but cannot restart it without an active load.
    CloseHandle(child.hProcess);
    if (error) *error = "crash monitor did not acknowledge readiness";
    return false;
  }
  state->process = child.hProcess;
  state->pid = child.dwProcessId;
  impl_ = std::move(state);
  return true;
}

int RunMonitor(const std::vector<std::string>& args) {
  if (args.size() < 5 || !args[0].starts_with("--parent=") ||
      !args[1].starts_with("--state=") || !args[2].starts_with("--ready=") ||
      !args[3].starts_with("--log=") || args[4] != "--") return 2;
  HANDLE parent = ParseHandle(std::string_view(args[0]).substr(9));
  HANDLE mapping = ParseHandle(std::string_view(args[1]).substr(8));
  HANDLE ready = ParseHandle(std::string_view(args[2]).substr(8));
  if (!parent || !mapping || !ready) return 2;
  auto* state = static_cast<Shared*>(MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Shared)));
  if (!state || state->magic != kMagic || state->parent != GetProcessId(parent)) {
    if (state) UnmapViewOfFile(state);
    return 2;
  }
  std::wstring image(32768, L'\0');
  DWORD length = DWORD(image.size());
  if (!QueryFullProcessImageNameW(parent, 0, image.data(), &length)) return 2;
  image.resize(length);
  if (!SetEvent(ready)) return 2;
  CloseHandle(ready);
  std::ofstream log(std::filesystem::path(Wide(args[3].substr(6))), std::ios::app);
  const auto started_ms = GetTickCount64();
  log << "monitor_start utc=" << UtcNow() << " pid=" << state->parent << '\n';
  log.flush();
  bool timed_out = false;
  uint32_t timeout_seconds = 0;
  DWORD wait = WAIT_FAILED;
  while ((wait = WaitForSingleObject(parent, 100)) == WAIT_TIMEOUT) {
    const auto attempt = Read(&state->attempt);
    if ((attempt & 3) != 1) continue;
    const auto deadline = Read(&state->deadline);
    const auto timeout_ms = Read(&state->timeout_ms);
    const auto now = NowMilliseconds();
    if (!DeadlineExpired(now, deadline) || Read(&state->attempt) != attempt) continue;
    if (InterlockedCompareExchange64(&state->attempt, attempt + 1, attempt) != attempt) continue;
    // Only this real inherited process handle can be terminated. The atomic claim
    // fences completion, manual exit and same-address re-entry from stale timers.
    if (TerminateProcess(parent, kTimeoutExit)) {
      timed_out = true;
      timeout_seconds = timeout_ms >= 60000 ? 60 : 30;
      log << "timeout_ms=" << timeout_ms << " elapsed_ms=" << now - deadline + timeout_ms
          << " generation=" << (attempt >> 2) << '\n';
    } else log << "timeout_termination_failed=" << GetLastError() << '\n';
    log.flush();
    // Never start a replacement until every old thread has actually exited.
    wait = WaitForSingleObject(parent, INFINITE);
    break;
  }
  if (wait != WAIT_OBJECT_0) return 2;
  DWORD exit_code = 0;
  if (!GetExitCodeProcess(parent, &exit_code)) return 2;
  const auto attempt = Read(&state->attempt);
  const bool loading = (attempt & 3) != 0;
  const auto parent_pid = state->parent;
  const bool recover_crash = state->recover_crashes && ShouldRestart(exit_code, loading);
  const bool recover = timed_out || recover_crash;
  const SharedSong failed = recover_crash && !timed_out && (attempt & 3) == 1
      ? state->song : SharedSong{};
  UnmapViewOfFile(state);
  CloseHandle(mapping);
  CloseHandle(parent);
  log << "parent_exit=" << std::hex << exit_code << std::dec
      << " loading=" << loading << " restart=" << recover
      << " utc=" << UtcNow() << " pid=" << parent_pid
      << " uptime_ms=" << GetTickCount64() - started_ms
      << " attempt=" << (attempt >> 2) << '\n';
  log.flush();
  if (!recover) return 0;
  PROCESS_INFORMATION replacement{};
  const auto recovery = RecoveryArguments({args.begin() + 5, args.end()}, timeout_seconds);
  const bool handed_off = failed.identity.front() &&
      SpawnWithFailedSong(image, recovery, attempt, failed, &replacement);
  if (failed.identity.front() && !handed_off) log << "failed_song_handoff_unavailable\n";
  if (!handed_off && !Spawn(std::filesystem::path(image), recovery, nullptr, 0, &replacement)) {
    log << "restart_failed=" << GetLastError() << '\n';
    return 3;
  }
  log << "replacement_pid=" << std::dec << replacement.dwProcessId << '\n';
  CloseHandle(replacement.hThread);
  CloseHandle(replacement.hProcess);
  return 0;
}
#else
struct Session::Impl {};
Session::Session() : impl_(std::make_unique<Impl>()) {}
Session::~Session() = default;
bool Session::Start(const std::filesystem::path&, const std::vector<std::string>&,
                    const std::filesystem::path&, std::string* error, bool) {
#if defined(RB_BLITZ_XBOX_UWP)
  if (error) *error = "the external song load monitor is unavailable on Xbox Dev Mode";
#else
  if (error) *error = "crash restart is supported on Windows only";
#endif
  return false;
}
void Session::SetLoading(bool, uint32_t, const FailedSong&) {}
uint32_t Session::monitor_pid() const { return 0; }
std::optional<FailedSong> ConsumeFailedSong(const std::vector<std::string>&) { return std::nullopt; }
int RunMonitor(const std::vector<std::string>&) { return 2; }
#endif
}  // namespace rb_blitz::platform::song_load
