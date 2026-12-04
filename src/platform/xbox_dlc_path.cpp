// SPDX-License-Identifier: GPL-2.0-only
#include "platform/xbox_dlc_path.h"

#include <fstream>
#include <system_error>

#include "fs/atomic_file.h"

namespace rb_blitz::platform::xbox {
namespace {

constexpr char kDlcPathFile[] = "dlc-path.txt";

}  // namespace

bool CanBrowseDlcDirectory(const std::filesystem::path& folder) {
  std::error_code error;
  if (!folder.is_absolute() || !std::filesystem::is_directory(folder, error)) return false;
  const std::filesystem::directory_iterator entries(folder, error);
  return !error;
}

std::filesystem::path SavedDlcDirectory(const std::filesystem::path& local_state) {
  std::ifstream input(local_state / kDlcPathFile, std::ios::binary);
  if (!input.is_open()) return {};
  // Bound the read to the maximum Windows path length in UTF-8.
  constexpr std::streamsize kMaxBytes = 4 * 32767;
  std::u8string bytes(kMaxBytes, u8'\0');
  input.read(reinterpret_cast<char*>(bytes.data()), kMaxBytes);
  if (!input.eof() || input.bad()) return {};
  bytes.resize(static_cast<std::size_t>(input.gcount()));
  while (!bytes.empty() && (bytes.back() == u8'\r' || bytes.back() == u8'\n')) bytes.pop_back();
  if (bytes.empty() || bytes.find_first_of(u8"\r\n") != std::u8string::npos ||
      bytes.find(u8'\0') != std::u8string::npos) return {};
  try {
    std::filesystem::path folder(bytes);
    if (folder.is_absolute()) return folder;
  } catch (const std::system_error&) {
    // Invalid path encoding can be left in a manually edited file.
  }
  return {};
}

std::filesystem::path ResolveDlcDirectory(const std::filesystem::path& local_state) {
  auto saved = SavedDlcDirectory(local_state);
  if (CanBrowseDlcDirectory(saved)) return saved;
  return local_state / "DLCs";
}

bool SaveDlcDirectory(const std::filesystem::path& local_state,
                      const std::filesystem::path& folder, std::string* error) {
  if (!folder.empty() && !CanBrowseDlcDirectory(folder)) {
    if (error) *error = "the chosen DLC directory is unavailable";
    return false;
  }
  const auto bytes = folder.u8string();
  return rb_blitz::fs::WriteAtomic(local_state / kDlcPathFile,
      {reinterpret_cast<const char*>(bytes.data()), bytes.size()}, error);
}

}  // namespace rb_blitz::platform::xbox
