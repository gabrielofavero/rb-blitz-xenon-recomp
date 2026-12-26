// SPDX-License-Identifier: GPL-2.0-only
#include "platform/xbox_dlc_path.h"

#include <fstream>
#include <system_error>

#include "fs/atomic_file.h"

#if defined(RB_BLITZ_XBOX_UWP)
#include <future>
#include <mutex>
#include <windows.h>
#include <fileapifromapp.h>
#include <unknwn.h>
#include <rex/logging/log_category.h>
#include <rex/platform/xbox_file_access.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Storage.h>
#include <winrt/Windows.Storage.AccessCache.h>
#include <winrt/Windows.Storage.FileProperties.h>
#include <winrt/Windows.Storage.Search.h>
#endif

namespace rb_blitz::platform::xbox {
namespace {

constexpr char kDlcPathFile[] = "dlc-path.txt";

bool WriteDlcPath(const std::filesystem::path& local_state, const std::filesystem::path& folder,
                  std::string* error) {
  const auto bytes = folder.u8string();
  return rb_blitz::fs::WriteAtomic(local_state / kDlcPathFile,
      {reinterpret_cast<const char*>(bytes.data()), bytes.size()}, error);
}

#if defined(RB_BLITZ_XBOX_UWP)
using namespace winrt::Windows::Storage;
namespace fs = std::filesystem;
namespace access = winrt::Windows::Storage::AccessCache;
using rex::platform::XboxFileInfo;

// The SDK declaration pulls in desktop-only shell interfaces in Store builds.
struct __declspec(uuid("5CA296B2-2C25-4D22-B785-B885C8201E6A")) IStorageItemHandleAccess
    : IUnknown {
  virtual HRESULT STDMETHODCALLTYPE Create(DWORD access, DWORD sharing, DWORD options,
                                           IUnknown* oplock_handler, HANDLE* handle) = 0;
};

struct SelectedFolder {
  fs::path path;
  StorageFolder folder{nullptr};
};

std::mutex g_folder_mutex;
SelectedFolder g_folder;

winrt::hstring FolderToken(const fs::path& path) {
  std::uint64_t hash = 14695981039346656037ull;
  for (const auto character : path.native()) {
    hash ^= static_cast<std::uint16_t>(character);
    hash *= 1099511628211ull;
  }
  return winrt::hstring(L"BlitzDLC-" + std::to_wstring(hash));
}

struct Apartment {
  Apartment() { winrt::init_apartment(); }
  ~Apartment() { winrt::uninit_apartment(); }
};

template <typename Task>
auto RunStorageTask(Task task) {
  const auto run = [&] {
    const Apartment apartment;
    return task();
  };
  APTTYPE type{};
  APTTYPEQUALIFIER qualifier{};
  // WinRT's asynchronous storage operations cannot be waited on from an STA.
  if (SUCCEEDED(CoGetApartmentType(&type, &qualifier)) &&
      (type == APTTYPE_STA || type == APTTYPE_MAINSTA)) {
    return std::async(std::launch::async, run).get();
  }
  return run();
}

std::optional<fs::path> RelativeToFolder(const fs::path& path, const fs::path& parent) {
  if (parent.empty() || !path.is_absolute()) return std::nullopt;
  const auto normalized = path.lexically_normal();
  const auto root = parent.lexically_normal();
  auto relative = normalized.begin();
  for (const auto& part : root) {
    if (part.empty()) continue;
    if (relative == normalized.end() ||
        CompareStringOrdinal(relative->c_str(), -1, part.c_str(), -1, TRUE) != CSTR_EQUAL) {
      return std::nullopt;
    }
    ++relative;
  }
  fs::path result;
  for (; relative != normalized.end(); ++relative) result /= *relative;
  return result;
}

SelectedFolder CurrentFolder() {
  std::lock_guard lock(g_folder_mutex);
  return g_folder;
}

IStorageItem FindPickedItem(const SelectedFolder& selection, const fs::path& relative) {
  IStorageItem item = selection.folder;
  for (const auto& part : relative) {
    if (!item) break;
    if (part.empty()) continue;
    const auto parent = item.try_as<StorageFolder>();
    if (!parent) return nullptr;
    item = parent.TryGetItemAsync(part.native()).get();
  }
  return item;
}

std::optional<XboxFileInfo> StatFromApp(const fs::path& path, bool* reparse_point = nullptr) {
  WIN32_FILE_ATTRIBUTE_DATA data{};
  if (!GetFileAttributesExFromAppW(path.c_str(), GetFileExInfoStandard, &data)) return std::nullopt;
  if (reparse_point) *reparse_point = (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
  const bool directory = (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
  return XboxFileInfo{.name = path.filename(),
      .size = (static_cast<rex::u64>(data.nFileSizeHigh) << 32) | data.nFileSizeLow,
      .write_time = (static_cast<rex::u64>(data.ftLastWriteTime.dwHighDateTime) << 32) |
                    data.ftLastWriteTime.dwLowDateTime,
      .directory = directory};
}

std::optional<std::vector<XboxFileInfo>> ListFromApp(const fs::path& path) {
  WIN32_FIND_DATAW data{};
  const HANDLE search = FindFirstFileExFromAppW((path / L"*").c_str(), FindExInfoBasic, &data,
                                               FindExSearchNameMatch, nullptr, 0);
  std::vector<XboxFileInfo> entries;
  if (search == INVALID_HANDLE_VALUE) {
    if (GetLastError() == ERROR_FILE_NOT_FOUND) {
      if (const auto info = StatFromApp(path); info && info->directory) return entries;
    }
    return std::nullopt;
  }
  do {
    const std::wstring_view name(data.cFileName);
    if (name == L"." || name == L".." || (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) continue;
    entries.push_back({.name = fs::path(name),
        .size = (static_cast<rex::u64>(data.nFileSizeHigh) << 32) | data.nFileSizeLow,
        .write_time = (static_cast<rex::u64>(data.ftLastWriteTime.dwHighDateTime) << 32) |
                      data.ftLastWriteTime.dwLowDateTime,
        .directory = (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0});
  } while (FindNextFileW(search, &data));
  const DWORD result = GetLastError();
  FindClose(search);
  return result == ERROR_NO_MORE_FILES ? std::make_optional(std::move(entries)) : std::nullopt;
}

XboxFileInfo FileInfo(const IStorageItem& item) {
  const bool directory = item.IsOfType(StorageItemTypes::Folder);
  XboxFileInfo info{.name = fs::path(item.Name().c_str()), .directory = directory};
  if (!directory) {
    const auto properties = item.GetBasicPropertiesAsync().get();
    info.size = properties.Size();
    info.write_time = properties.DateModified().time_since_epoch().count();
  }
  return info;
}

HANDLE OpenFromApp(const fs::path& path, DWORD sharing) {
  const auto handle = CreateFile2FromAppW(path.c_str(), GENERIC_READ, sharing, OPEN_EXISTING, nullptr);
  return handle == INVALID_HANDLE_VALUE ? nullptr : handle;
}

HANDLE OpenGrantedFile(const IStorageItem& item, DWORD sharing) {
  if (!item || !item.IsOfType(StorageItemTypes::File)) return nullptr;
  const auto access = item.try_as<IStorageItemHandleAccess>();
  if (!access) return nullptr;
  HANDLE handle = INVALID_HANDLE_VALUE;
  if (FAILED(access->Create(FILE_GENERIC_READ, sharing, 0, nullptr, &handle)) ||
      handle == INVALID_HANDLE_VALUE) {
    return nullptr;
  }
  return handle;
}

void* OpenPickedFile(const fs::path& path, rex::u32 sharing) {
  const auto selection = CurrentFolder();
  const auto relative = RelativeToFolder(path, selection.path);
  if (!relative) return nullptr;
  if (const auto file = OpenFromApp(path, sharing)) return file;
  try {
    if (!selection.folder) return nullptr;
    return RunStorageTask([&] { return OpenGrantedFile(FindPickedItem(selection, *relative), sharing); });
  } catch (const winrt::hresult_error&) {
  }
  return nullptr;
}

std::optional<XboxFileInfo> StatPickedFile(const fs::path& path) {
  const auto selection = CurrentFolder();
  const auto relative = RelativeToFolder(path, selection.path);
  if (!relative) return std::nullopt;
  if (auto direct = StatFromApp(path)) return direct;
  try {
    if (!selection.folder) return std::nullopt;
    return RunStorageTask([&]() -> std::optional<XboxFileInfo> {
      if (const auto item = FindPickedItem(selection, *relative)) return FileInfo(item);
      return std::nullopt;
    });
  } catch (const winrt::hresult_error&) {
  }
  return std::nullopt;
}

std::optional<std::vector<XboxFileInfo>> ListPickedFiles(const fs::path& path) {
  const auto selection = CurrentFolder();
  const auto relative = RelativeToFolder(path, selection.path);
  if (!relative) return std::nullopt;
  if (auto direct = ListFromApp(path)) return direct;
  try {
    if (!selection.folder) return std::nullopt;
    return RunStorageTask([&]() -> std::optional<std::vector<XboxFileInfo>> {
      const auto item = FindPickedItem(selection, *relative);
      const auto folder = item ? item.try_as<StorageFolder>() : nullptr;
      if (!folder) return std::nullopt;
      std::vector<XboxFileInfo> entries;
      for (const auto& child : folder.GetItemsAsync().get()) entries.push_back(FileInfo(child));
      return entries;
    });
  } catch (const winrt::hresult_error&) {
    return std::nullopt;
  }
}

void SetPickedFolder(const fs::path& path, const StorageFolder& folder) {
  {
    std::lock_guard lock(g_folder_mutex);
    g_folder = {path, folder};
  }
  static constexpr rex::platform::XboxFileAccess callbacks{OpenPickedFile, StatPickedFile,
                                                           ListPickedFiles};
  rex::platform::SetXboxFileAccess(path.empty() ? nullptr : &callbacks);
}

void ForgetPickedFolder(const fs::path& path) {
  if (path.empty()) return;
  try {
    const auto list = access::StorageApplicationPermissions::FutureAccessList();
    if (const auto token = FolderToken(path); list.ContainsItem(token)) list.Remove(token);
  } catch (const winrt::hresult_error&) {
  }
}
#endif

}  // namespace

bool CanBrowseDlcDirectory(const std::filesystem::path& folder, std::error_code* reason) {
  std::error_code error;
  if (!folder.is_absolute()) {
    error = std::make_error_code(std::errc::invalid_argument);
  } else if (std::filesystem::is_directory(folder, error)) {
    const std::filesystem::directory_iterator entries(folder, error);
  } else if (!error) {
    error = std::make_error_code(std::errc::not_a_directory);
  }
#if defined(RB_BLITZ_XBOX_UWP)
  if (error && folder.is_absolute() && ListFromApp(folder)) error.clear();
#endif
  if (reason) *reason = error;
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
#if defined(RB_BLITZ_XBOX_UWP)
  if (!saved.empty()) {
    SetPickedFolder(saved, nullptr);
    try {
      const auto folder = RunStorageTask([&] {
        const auto list = access::StorageApplicationPermissions::FutureAccessList();
        const auto token = FolderToken(saved);
        return list.ContainsItem(token) ? list.GetFolderAsync(token).get() : StorageFolder{nullptr};
      });
      if (folder) SetPickedFolder(saved, folder);
    } catch (const winrt::hresult_error& failure) {
      REXLOG_WARN("xbox_dlc: could not reopen the selected folder: {}", winrt::to_string(failure.message()));
    }
    return saved;
  }
#else
  if (CanBrowseDlcDirectory(saved)) return saved;
#endif
  return local_state / "DLCs";
}

bool SaveDlcDirectory(const std::filesystem::path& local_state,
                      const std::filesystem::path& folder, std::string* error) {
  std::error_code reason;
  if (!folder.empty() && !CanBrowseDlcDirectory(folder, &reason)) {
#if defined(RB_BLITZ_XBOX_UWP)
    try {
      const auto selection = CurrentFolder();
      if (const auto relative = RelativeToFolder(folder, selection.path); selection.folder && relative) {
        const auto saved = RunStorageTask([&]() -> std::optional<bool> {
          const auto item = FindPickedItem(selection, *relative);
          if (const auto child = item ? item.try_as<StorageFolder>() : nullptr) {
            return SavePickedDlcDirectory(local_state, child, error);
          }
          return std::nullopt;
        });
        if (saved) return *saved;
      }
    } catch (const winrt::hresult_error&) {
    }
#endif
    if (error) *error = "the chosen DLC directory is unavailable: " + reason.message();
    return false;
  }
#if defined(RB_BLITZ_XBOX_UWP)
  const auto previous = SavedDlcDirectory(local_state);
#endif
  if (!WriteDlcPath(local_state, folder, error)) return false;
#if defined(RB_BLITZ_XBOX_UWP)
  if (previous != folder) {
    SetPickedFolder(folder, nullptr);
    ForgetPickedFolder(previous);
  }
#endif
  return true;
}

#if defined(RB_BLITZ_XBOX_UWP)
std::optional<std::vector<XboxFileInfo>> ListXboxDlcFiles(const fs::path& path) {
  if (auto files = ListFromApp(path)) return files;
  return ListPickedFiles(path);
}

std::optional<XboxFileInfo> StatXboxDlcFile(const fs::path& path) {
  bool reparse_point = false;
  if (const auto info = StatFromApp(path, &reparse_point)) {
    // The link's timestamp cannot validate the contents of its target.
    return reparse_point ? std::nullopt : info;
  }
  return StatPickedFile(path);
}

std::optional<std::vector<fs::path>> ListXboxDlcFolders(const fs::path& path) {
  std::vector<fs::path> folders;
  auto entries = ListFromApp(path);
  if (!entries) {
    std::error_code error;
    for (fs::directory_iterator it(path, error), end; !error && it != end; it.increment(error)) {
      std::error_code status_error;
      if (fs::is_directory(it->symlink_status(status_error))) folders.push_back(it->path());
    }
    if (!error) return folders;
    folders.clear();
  }
  if (entries) {
    for (const auto& entry : *entries) {
      if (entry.directory) folders.push_back(path / entry.name);
    }
    return folders;
  }
  const auto selection = CurrentFolder();
  const auto relative = RelativeToFolder(path, selection.path);
  if (!relative || !selection.folder) return std::nullopt;
  try {
    return RunStorageTask([&]() -> std::optional<std::vector<fs::path>> {
      const auto item = FindPickedItem(selection, *relative);
      const auto folder = item ? item.try_as<StorageFolder>() : nullptr;
      if (!folder) return std::nullopt;
      for (const auto& child : folder.GetFoldersAsync().get()) folders.push_back(path / child.Name().c_str());
      return folders;
    });
  } catch (const winrt::hresult_error&) {
    return std::nullopt;
  }
}

bool SavePickedDlcDirectory(const fs::path& local_state, const StorageFolder& source,
                            std::string* error) {
  const auto previous = SavedDlcDirectory(local_state);
  const fs::path path(source.Path().c_str());
  if (!path.is_absolute()) {
    if (error) *error = "the selected folder has no Xbox filesystem path";
    return false;
  }
  const bool direct = CanBrowseDlcDirectory(path);
  try {
    if (!direct) {
      const auto files = source.GetFilesAsync(Search::CommonFileQuery::DefaultQuery, 0, 1).get();
      for (const auto& file : files) {
        winrt::handle handle{OpenFromApp(fs::path(file.Path().c_str()), FILE_SHARE_READ)};
        if (!handle) handle.attach(OpenGrantedFile(file, FILE_SHARE_READ));
        if (!handle) {
          if (error) *error = "Xbox did not grant direct file reads in this folder";
          return false;
        }
      }
    }
    access::StorageApplicationPermissions::FutureAccessList().AddOrReplace(FolderToken(path), source);
  } catch (const winrt::hresult_error& failure) {
    if (direct) return SaveDlcDirectory(local_state, path, error);
    if (error) *error = winrt::to_string(failure.message());
    return false;
  }
  if (!WriteDlcPath(local_state, path, error)) {
    if (previous != path) ForgetPickedFolder(path);
    return false;
  }
  SetPickedFolder(path, source);
  if (previous != path) ForgetPickedFolder(previous);
  REXLOG_INFO("xbox_dlc: selected '{}' (native read access: {})", winrt::to_string(path.native()), direct);
  return true;
}

bool ReadXboxDlcPrefix(const fs::path& path, std::span<char> prefix,
                       std::size_t& read, std::uintmax_t& size) {
  const winrt::handle handle{OpenPickedFile(path, FILE_SHARE_READ)};
  if (!handle) return false;
  LARGE_INTEGER length{};
  DWORD bytes = 0;
  if (!GetFileSizeEx(handle.get(), &length) || length.QuadPart < 0 ||
      !ReadFile(handle.get(), prefix.data(), static_cast<DWORD>(prefix.size()), &bytes, nullptr)) {
    return false;
  }
  read = bytes;
  size = static_cast<std::uintmax_t>(length.QuadPart);
  return true;
}
#endif

}  // namespace rb_blitz::platform::xbox
