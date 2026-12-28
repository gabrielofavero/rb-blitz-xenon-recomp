/**
 * @file        base/relaunch_win.cpp
 *
 * @copyright   Copyright (c) 2026 Tom Clay <tomc@tctechstuff.com>
 *              All rights reserved.
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include <rex/platform/process.h>

#include <format>
#include <string>

#include <windows.h>

#include <rex/platform/file.h>
#include <rex/platform.h>

namespace rex::platform {
namespace {

std::wstring Widen(std::string_view text) {
  const i32 length =
      MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<i32>(text.size()), nullptr, 0);
  std::wstring wide(static_cast<size_t>(length), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<i32>(text.size()), wide.data(), length);
  return wide;
}

void AppendQuoted(std::wstring& command, std::wstring_view arg) {
  command += L" \"";
  size_t backslashes = 0;
  for (wchar_t ch : arg) {
    if (ch == L'\\') {
      ++backslashes;
      continue;
    }
    command.append(ch == L'"' ? backslashes * 2 + 1 : backslashes, L'\\');
    command += ch;
    backslashes = 0;
  }
  command.append(backslashes * 2, L'\\');
  command += L'"';
}

Result<void> Spawn(const std::filesystem::path& exe, std::span<const std::string> args,
                   const std::filesystem::path& working_directory) {
#if REX_PLATFORM_XBOX_UWP
  (void)exe;
  (void)args;
  (void)working_directory;
  return Err<void>(ErrorCategory::kNotImplemented, "process launch in Xbox Dev Mode");
#else
  std::wstring command = detail::BuildCommandLine(exe.wstring(), args);
  STARTUPINFOW startup{};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION process{};
  if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr,
                      working_directory.empty() ? nullptr : working_directory.c_str(), &startup,
                      &process)) {
    return Err<void>(ErrorCategory::kPlatform,
                     std::format("CreateProcessW failed ({})", GetLastError()));
  }
  AllowSetForegroundWindow(process.dwProcessId);
  CloseHandle(process.hThread);
  CloseHandle(process.hProcess);
  return Ok();
#endif
}

}  // namespace

std::wstring detail::BuildCommandLine(std::wstring_view exe, std::span<const std::string> args) {
  std::wstring command = L"\"" + std::wstring(exe) + L"\"";
  for (const std::string& arg : args) {
    AppendQuoted(command, Widen(arg));
  }
  return command;
}

[[nodiscard]] Result<void> Relaunch(std::span<const std::string> args) {
  return Spawn(platform::GetExecutablePath(), args, {});
}

[[nodiscard]] Result<void> Relaunch(const std::filesystem::path& exe,
                                    std::span<const std::string> args,
                                    const std::filesystem::path& working_directory) {
  return Spawn(exe, args, working_directory);
}

bool CanRelaunch() {
#if REX_PLATFORM_XBOX_UWP
  return false;
#else
  return true;
#endif
}

}  // namespace rex::platform
