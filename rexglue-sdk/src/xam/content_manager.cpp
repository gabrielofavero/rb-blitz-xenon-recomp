/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2020 Ben Vanik. All rights reserved.                             *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 *
 * @modified    Tom Clay, 2026 - Adapted for ReXGlue runtime
 */

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <system_error>
#include <unordered_set>

#include <format>

#include <rex/filesystem/mount.h>
#include <rex/filesystem/file_system.h>
#include <rex/filesystem/stfs.h>
#include <rex/kernel/types/content.h>
#include <rex/logging/log_category.h>
#include <rex/platform/file.h>
#include <rex/platform/xbox_file_access.h>
#include <rex/kernel/module.h>
#include <rex/string/text.h>
#include <rex/kernel/title_runtime.h>
#include <rex/kernel/types/status.h>
#include <rex/kernel/object/object_pin.h>
#include <rex/kernel/object/object_table.h>
#include <rex/xam/app_manager.h>
#include <rex/xam/device.h>
#include <rex/xam/user_profile.h>
#include <rex/kernel/object/file_object.h>
#include <rex/kernel/object/module_object.h>
#include <rex/kernel/object/object.h>

#include "xam/content_manager.h"
#include "xam/xam_module.h"
#include <rex/kernel/types/xex.h>
#include <rex/xam/title_lifecycle.h>
#include <rex/filesystem/file_system_factory.h>

namespace rex::xam {

ContentPackage::ContentPackage(filesystem::IFileSystem& file_system, u32 device_index,
                               const std::string_view root_name,
                               const kernel::XCONTENT_AGGREGATE_DATA& data,
                               const std::filesystem::path& package_path, bool read_only, bool external,
                               std::shared_ptr<const filesystem::MountValidator> validator,
                               std::shared_ptr<const filesystem::HostFileTail> tail)
    : file_system_(file_system), root_name_(root_name), package_path_(package_path), license_(0) {
  device_path_ = std::format("\\Device\\Content\\{0}\\", device_index);
  content_data_ = data;
  external_ = external;

  auto* fs = &file_system_;
  std::error_code ec;
  bool folder = std::filesystem::is_directory(package_path, ec);
#if REX_PLATFORM_XBOX_UWP
  if (external && !folder && ec) {
    if (const auto info = platform::StatXboxFile(package_path)) folder = info->directory;
  }
#endif
  filesystem::MountEntry entry;
  entry.path = device_path_;
  entry.type = folder ? filesystem::ProviderType::kHostDirectory : filesystem::ProviderType::kSTFS;
  entry.source = package_path;
  entry.validator = std::move(validator);
  entry.tail = std::move(tail);
  entry.flags = folder && !read_only ? filesystem::MountFlags::kWritable
                                    : filesystem::MountFlags::kNone;
  // Discovery mounts every uncached package to read small metadata files.
  // Resolve large streams only if the validator or guest opens their data.
  if (external && !folder && entry.validator) entry.flags |= filesystem::MountFlags::kMetadataScan;
  if (auto mounted = fs->Mount(entry); !mounted) {
    REXSYS_WARN("content package '{}' is not mounted, {}", rex::string::PathToUTF8(package_path),
                mounted.error().message);
    return;
  }
  mounted_ = true;
  if (auto linked = fs->Link(root_name_ + ":", device_path_); !linked) {
    REXSYS_WARN("content root '{}:' is not linked, {}", root_name_, linked.error().message);
    return;
  }
  linked_ = true;
}

ContentPackage::~ContentPackage() {
  log::NoThrow(log::system, [this] {
    if (!mounted_) return;
    auto* fs = &file_system_;
    if (auto unlinked = linked_ ? fs->Unlink(root_name_ + ":") : Ok(); !unlinked) {
      REXSYS_DEBUG("{}", unlinked.error().message);
    }
    if (auto unmounted = fs->Unmount(device_path_); !unmounted) {
      REXSYS_DEBUG("{}", unmounted.error().message);
    }
  });
}

void ContentPackage::LoadPackageLicenseMask(const std::filesystem::path& header_path) {
  if (!std::filesystem::exists(header_path)) {
    return;
  }

  std::ifstream file(header_path, std::ios::binary);
  if (!file) {
    return;
  }

  std::error_code ec;
  auto file_size = std::filesystem::file_size(header_path, ec);
  if (ec || file_size < sizeof(kernel::XCONTENT_AGGREGATE_DATA) + sizeof(license_)) {
    return;
  }

  file.seekg(sizeof(kernel::XCONTENT_AGGREGATE_DATA));
  file.read(reinterpret_cast<char*>(&license_), sizeof(license_));
}

namespace {

constexpr std::string_view kGameUserContentDirName = "profile";

bool IsPackageName(std::string_view name) {
  return !name.empty() && name.size() <= 42 && name != "." && name != ".." &&
         name.find_first_of("\\/:\0", 0, 4) == std::string_view::npos;
}

}  // namespace

ContentManager::ContentManager(const XAMTitle& title, rex::xam::UserProfile& user_profile)
    : title_(title), root_path_(title.user_data_root), user_profile_(user_profile) {}

ContentManager::~ContentManager() = default;

std::filesystem::path ContentManager::ResolvePackageRoot(u64 xuid,
                                                         rex::kernel::XContentType content_type,
                                                         u32 title_id) const {
  if (title_id == kernel::kRunningTitleID) {
    title_id = this->GetTitleID();
  }
  auto xuid_str = std::format("{:016X}", xuid);
  auto title_id_str = std::format("{:08X}", title_id);
  auto content_type_str = std::format("{:08X}", static_cast<u32>(content_type));

  // Layout is content_root/xuid/title_id/content_type/
  return detail::ResolveChain(root_path_, xuid_str, title_id_str, content_type_str);
}

std::filesystem::path ContentManager::ResolvePrimaryPackagePath(
    u64 xuid, const kernel::XCONTENT_AGGREGATE_DATA& data) const {
  u64 used_xuid =
      (data.xuid != static_cast<u64>(-1) && data.xuid != 0) ? static_cast<u64>(data.xuid) : xuid;

  if (data.content_type == rex::kernel::XContentType::kMarketplaceContent) {
    used_xuid = 0;
  }

  auto package_root = ResolvePackageRoot(used_xuid, data.content_type, data.title_id);
  return rex::platform::ResolveEntryCase(package_root, data.GetFileName());
}

Result<void> ContentManager::ReplaceContentSources(ContentSources sources) {
  std::unordered_set<std::string> identities;
  for (const auto& item : sources.items) {
    if (!IsPackageName(item.file_name) || item.host_path.empty() ||
        item.title_id == kernel::kRunningTitleID || item.content_type == kernel::XContentType::kInvalid) {
      return Err(ErrorCategory::kValidation, "external content has an invalid identity or host path");
    }
    const auto identity = std::format("{:08X}/{:08X}/{}", item.title_id,
        static_cast<u32>(item.content_type), string::utf8_lower_ascii(item.file_name));
    if (!identities.insert(identity).second) {
      return Err(ErrorCategory::kValidation, "external content has duplicate guest identities");
    }
  }
  auto snapshot = std::make_shared<const ContentSources>(std::move(sources));
  {
    std::lock_guard lock(sources_mutex_);
    sources_ = std::move(snapshot);
  }
  return Ok();
}

void ContentManager::SetContentValidator(filesystem::MountValidator validator) {
  auto callback = validator ? std::make_shared<const filesystem::MountValidator>(std::move(validator)) : nullptr;
  std::lock_guard lock(sources_mutex_);
  validator_ = std::move(callback);
}

std::shared_ptr<const ContentSources> ContentManager::GetContentSources() const {
  std::lock_guard lock(sources_mutex_);
  return sources_;
}

std::filesystem::path ContentManager::ResolveStructuredRoot(
    const ContentSources& sources, kernel::XContentType type, u32 title_id) const {
  if (title_id == kernel::kRunningTitleID) title_id = GetTitleID();
  return detail::ResolveChain(sources.structured_root, std::format("{:08X}", title_id),
                              std::format("{:08X}", static_cast<u32>(type)));
}

ContentManager::ResolvedSource ContentManager::ResolvePackageSource(
    u64 xuid, const kernel::XCONTENT_AGGREGATE_DATA& data) const {
  const auto primary = ResolvePrimaryPackagePath(xuid, data);
  std::error_code ec;
  if (std::filesystem::exists(primary, ec)) return {primary, false};
  const std::string name = data.GetFileName();
  if (!IsPackageName(name)) return {primary, false};
  const auto sources = GetContentSources();
  if (!sources->structured_root.empty()) {
    auto structured = platform::ResolveEntryCase(
        ResolveStructuredRoot(*sources, data.content_type, data.title_id), name);
    if (std::filesystem::exists(structured, ec)) return {std::move(structured), true};
  }
  const u32 title_id = data.title_id == kernel::kRunningTitleID ? GetTitleID() : u32(data.title_id);
  for (const auto& item : sources->items) {
    if (item.title_id == title_id && item.content_type == data.content_type &&
        string::utf8_equal_case(item.file_name, name)) return {item.host_path, true, item.tail};
  }
  return {primary, false};
}

std::filesystem::path ContentManager::ResolvePackageHeaderPath(
    const std::string_view file_name, u64 xuid, u32 title_id,
    rex::kernel::XContentType content_type) const {
  if (title_id == kernel::kRunningTitleID) {
    title_id = this->GetTitleID();
  }

  if (content_type == rex::kernel::XContentType::kMarketplaceContent) {
    xuid = 0;
  }

  auto xuid_str = std::format("{:016X}", xuid);
  auto title_id_str = std::format("{:08X}", title_id);
  auto content_type_str = std::format("{:08X}", static_cast<u32>(content_type));
  std::string final_name = std::string(file_name) + ".header";

  // Layout is content_root/xuid/title_id/Headers/content_type/filename.header
  return detail::ResolveChain(root_path_, xuid_str, title_id_str, detail::kGameContentHeaderDirName,
                              content_type_str, final_name);
}

std::filesystem::path ContentManager::ResolveHeaderPathFor(
    u64 xuid, const kernel::XCONTENT_AGGREGATE_DATA& data) const {
  const u64 used_xuid =
      (data.xuid != static_cast<u64>(-1) && data.xuid != 0) ? static_cast<u64>(data.xuid) : xuid;
  return ResolvePackageHeaderPath(data.GetFileName(), used_xuid, data.title_id, data.content_type);
}

std::vector<kernel::XCONTENT_AGGREGATE_DATA> ContentManager::ListContent(
    u32 device_id, u64 xuid, rex::kernel::XContentType content_type, u32 title_id) {
  std::vector<kernel::XCONTENT_AGGREGATE_DATA> result;

  if (title_id == kernel::kRunningTitleID) {
    title_id = this->GetTitleID();
  }

  std::unordered_set<std::string> names;
  const auto append = [&](const std::filesystem::path& root, u64 owner, bool read_headers) {
    std::error_code ec;
    for (const auto& child : std::filesystem::directory_iterator(root, ec)) {
      const std::string name = string::PathToUTF8(child.path().filename());
      if (!IsPackageName(name) || !IsContentEnabled(title_id, content_type, name)) continue;
      if (!child.is_directory(ec) && !title_.file_system_factory.ReadPackageHeader(child.path())) continue;
      if (!names.insert(string::utf8_lower_ascii(name)).second) continue;
      if (read_headers) {
        if (auto header = ReadContentHeaderFile(name, owner, title_id, content_type)) {
          result.emplace_back(*header);
          continue;
        }
      }
      kernel::XCONTENT_AGGREGATE_DATA data{};
      data.device_id = device_id;
      data.content_type = content_type;
      data.SetDisplayName(string::ToUTF16(name));
      data.SetFileName(name);
      data.title_id = title_id;
      data.xuid = owner;
      result.emplace_back(data);
    }
  };
  append(ResolvePackageRoot(xuid, content_type, title_id), xuid, true);
  const auto sources = GetContentSources();
  if (xuid == 0 || user_profile_.GetXUID() == 0) {
    if (!sources->structured_root.empty()) {
      append(ResolveStructuredRoot(*sources, content_type, title_id), 0, false);
    }
    for (const auto& item : sources->items) {
      if (item.title_id != title_id || item.content_type != content_type ||
          !IsContentEnabled(title_id, content_type, item.file_name)) continue;
      if (!names.insert(string::utf8_lower_ascii(item.file_name)).second) continue;
      kernel::XCONTENT_AGGREGATE_DATA data{};
      data.device_id = device_id;
      data.content_type = content_type;
      data.SetDisplayName(string::ToUTF16(item.file_name));
      data.SetFileName(item.file_name);
      data.title_id = title_id;
      data.xuid = 0;
      result.emplace_back(data);
    }
  }

  return result;
}

std::unique_ptr<ContentPackage> ContentManager::ResolvePackage(
    const std::string_view root_name, u64 xuid, const kernel::XCONTENT_AGGREGATE_DATA& data) {
  auto source = ResolvePackageSource(xuid, data);
  auto package_path = source.path;
#if REX_PLATFORM_XBOX_UWP
  std::error_code ec;
  if (!std::filesystem::exists(package_path, ec) &&
      !(source.external && platform::StatXboxFile(package_path))) {
#else
  if (!std::filesystem::exists(package_path)) {
#endif
    return nullptr;
  }
  if (!source.external) {
    if (const auto installed = FindInPlaceSource(xuid, data)) {
      if (!std::filesystem::exists(*installed)) return nullptr;
      package_path = *installed;
    }
  }
  std::shared_ptr<const filesystem::MountValidator> validator;
  {
    std::lock_guard lock(sources_mutex_);
    validator = validator_;
  }
  auto package = std::make_unique<ContentPackage>(title_.file_system, ++device_count_, root_name,
                                                  data, package_path, source.external, source.external,
                                                  std::move(validator), source.tail);
  if (!package->IsMounted()) return nullptr;
  if (auto info = InspectPackage(package_path)) {
    package->SetPackageLicense(info->license_mask);
  }
  return package;
}

bool ContentManager::HasContent(u64 xuid, const kernel::XCONTENT_AGGREGATE_DATA& data) {
  const u32 title_id =
      data.title_id == kernel::kRunningTitleID ? GetTitleID() : static_cast<u32>(data.title_id);
  if (!IsContentEnabled(title_id, data.content_type, data.GetFileName())) {
    return false;
  }
  const auto source = ResolvePackageSource(xuid, data);
#if REX_PLATFORM_XBOX_UWP
  std::error_code ec;
  return std::filesystem::exists(source.path, ec) ||
         (source.external && platform::StatXboxFile(source.path).has_value());
#else
  return std::filesystem::exists(source.path);
#endif
}

Result<void> ContentManager::WriteContentHeaderFile(u64 xuid, kernel::XCONTENT_AGGREGATE_DATA data,
                                                    u32 license_mask) {
  if (data.title_id == static_cast<u32>(-1)) {
    data.title_id = this->GetTitleID();
  }
  if (data.xuid == static_cast<u64>(-1)) {
    data.xuid = xuid;
  }
  auto header_path = ResolveHeaderPathFor(xuid, data);
  auto parent_path = header_path.parent_path();

  if (!std::filesystem::exists(parent_path)) {
    if (!std::filesystem::create_directories(parent_path)) {
      return Err(kernel::XResultError(kernel::X_ERROR_ACCESS_DENIED));
    }
  }

  std::vector<u8> header(sizeof(kernel::XCONTENT_AGGREGATE_DATA) +
                         (license_mask != 0 ? sizeof(license_mask) : 0));
  std::memcpy(header.data(), &data, sizeof(kernel::XCONTENT_AGGREGATE_DATA));
  if (license_mask != 0) {
    std::memcpy(header.data() + sizeof(kernel::XCONTENT_AGGREGATE_DATA), &license_mask,
                sizeof(license_mask));
  }
  if (!platform::WriteHostFile(header_path, header)) {
    return Err(kernel::XResultError(kernel::X_ERROR_FILE_NOT_FOUND));
  }
  return Ok();
}

Result<kernel::XCONTENT_AGGREGATE_DATA> ContentManager::ReadContentHeaderFile(
    const std::string_view file_name, u64 xuid, u32 title_id,
    rex::kernel::XContentType content_type) const {
  auto header_file_path = ResolvePackageHeaderPath(file_name, xuid, title_id, content_type);
  constexpr u32 kHeaderSize = sizeof(kernel::XCONTENT_AGGREGATE_DATA);

  if (!std::filesystem::exists(header_file_path)) {
    return Err<kernel::XCONTENT_AGGREGATE_DATA>(
        kernel::XResultError(kernel::X_ERROR_FILE_NOT_FOUND));
  }

  std::ifstream file(header_file_path, std::ios::binary);
  if (!file) {
    return Err<kernel::XCONTENT_AGGREGATE_DATA>(
        kernel::XResultError(kernel::X_ERROR_FILE_NOT_FOUND));
  }

  std::array<u8, kHeaderSize> buffer;
  if (!file.read(reinterpret_cast<char*>(buffer.data()), kHeaderSize)) {
    return Err<kernel::XCONTENT_AGGREGATE_DATA>(
        kernel::XResultError(kernel::X_ERROR_FILE_NOT_FOUND));
  }

  kernel::XCONTENT_AGGREGATE_DATA data;
  std::memcpy(&data, buffer.data(), buffer.size());
  return data;
}

Result<void> ContentManager::CreateContent(const std::string_view root_name, u64 xuid,
                                           const kernel::XCONTENT_AGGREGATE_DATA& data) {
  {
    std::lock_guard lock(mutex_);
    if (open_packages_.count(string::StringKeyIgnoreCase(root_name))) {
      return Err(kernel::XResultError(kernel::X_ERROR_ALREADY_EXISTS));
    }
  }

  auto package_path = ResolvePrimaryPackagePath(xuid, data);
  if (std::filesystem::exists(package_path)) {
    return Err(kernel::XResultError(kernel::X_ERROR_ALREADY_EXISTS));
  }
  if (!std::filesystem::create_directories(package_path)) {
    return Err(kernel::XResultError(kernel::X_ERROR_ACCESS_DENIED));
  }
  auto package = ResolvePackage(root_name, xuid, data);
  if (!package) return Err(kernel::XResultError(kernel::X_ERROR_ACCESS_DENIED));

  {
    std::lock_guard lock(mutex_);
    if (open_packages_.count(string::StringKeyIgnoreCase(root_name))) {
      return Err(kernel::XResultError(kernel::X_ERROR_ALREADY_EXISTS));
    }
    open_packages_.emplace(string::StringKeyIgnoreCase::Create(root_name), std::move(package));
  }
  return Ok();
}

Result<u32> ContentManager::OpenContent(const std::string_view root_name, u64 xuid,
                                        const kernel::XCONTENT_AGGREGATE_DATA& data) {
  {
    std::lock_guard lock(mutex_);
    if (open_packages_.count(string::StringKeyIgnoreCase(root_name))) {
      return Err<u32>(kernel::XResultError(kernel::X_ERROR_ALREADY_EXISTS));
    }
  }

  const u32 title_id =
      data.title_id == kernel::kRunningTitleID ? GetTitleID() : static_cast<u32>(data.title_id);
  if (!IsContentEnabled(title_id, data.content_type, data.GetFileName())) {
    return Err<u32>(kernel::XResultError(kernel::X_ERROR_FILE_NOT_FOUND));
  }
  auto package = ResolvePackage(root_name, xuid, data);
  if (!package) {
    return Err<u32>(kernel::XResultError(kernel::X_ERROR_FILE_NOT_FOUND));
  }
  package->LoadPackageLicenseMask(ResolveHeaderPathFor(xuid, data));
  u32 license = package->GetPackageLicense();
  if (license == 0 && package->IsExternal()) {
    if (const auto* setting = GetXAMSettings().license_mask) license = setting->Get();
  }

  {
    std::lock_guard lock(mutex_);
    if (open_packages_.count(string::StringKeyIgnoreCase(root_name))) {
      return Err<u32>(kernel::XResultError(kernel::X_ERROR_ALREADY_EXISTS));
    }
    open_packages_.emplace(string::StringKeyIgnoreCase::Create(root_name), std::move(package));
  }
  return license;
}

Result<void> ContentManager::CloseContent(const std::string_view root_name) {
  std::string open_root_name;
  {
    std::lock_guard lock(mutex_);
    auto it = open_packages_.find(string::StringKeyIgnoreCase(root_name));
    if (it == open_packages_.end()) {
      return Err(kernel::XResultError(kernel::X_ERROR_FILE_NOT_FOUND));
    }
    open_root_name = it->first.GetView();
  }
  CloseOpenedFilesFromContent(open_root_name);
  DetachPackage(open_root_name);
  return Ok();
}

Result<std::vector<u8>> ContentManager::GetContentThumbnail(
    u64 xuid, const kernel::XCONTENT_AGGREGATE_DATA& data) {
  auto package_path = ResolvePackageSource(xuid, data).path;
  auto thumb_path = package_path / detail::kThumbnailFileName;
  std::lock_guard lock(mutex_);
  if (std::filesystem::exists(thumb_path)) {
    return platform::ReadHostFile(thumb_path);
  } else {
    return Err<std::vector<u8>>(kernel::XResultError(kernel::X_ERROR_FILE_NOT_FOUND));
  }
}

Result<void> ContentManager::SetContentThumbnail(u64 xuid,
                                                 const kernel::XCONTENT_AGGREGATE_DATA& data,
                                                 std::vector<u8> buffer) {
  auto package_path = ResolvePrimaryPackagePath(xuid, data);
  std::lock_guard lock(mutex_);
  std::filesystem::create_directories(package_path);
  if (std::filesystem::exists(package_path)) {
    auto thumb_path = package_path / detail::kThumbnailFileName;
    if (!platform::WriteHostFile(thumb_path, buffer)) {
      return Err(kernel::XResultError(kernel::X_ERROR_ACCESS_DENIED));
    }
    return Ok();
  } else {
    return Err(kernel::XResultError(kernel::X_ERROR_FILE_NOT_FOUND));
  }
}

Result<void> ContentManager::DeleteContent(u64 xuid, const kernel::XCONTENT_AGGREGATE_DATA& data) {
  auto package_path = ResolvePrimaryPackagePath(xuid, data);
  u64 used_xuid =
      (data.xuid != static_cast<u64>(-1) && data.xuid != 0) ? static_cast<u64>(data.xuid) : xuid;
  auto header_path =
      ResolvePackageHeaderPath(data.GetFileName(), used_xuid, data.title_id, data.content_type);
  const std::filesystem::path manifest_path = ResolveManifestPath(used_xuid, data);
  const u32 title_id =
      data.title_id == kernel::kRunningTitleID ? GetTitleID() : static_cast<u32>(data.title_id);

  {
    std::lock_guard lock(mutex_);

    if (IsContentOpen(data)) {
      return Err(kernel::XResultError(kernel::X_ERROR_ACCESS_DENIED));
    }

    std::error_code ec;
    auto dir_removed = std::filesystem::remove_all(package_path, ec);
    if (ec ||
        std::filesystem::status(package_path, ec).type() != std::filesystem::file_type::not_found) {
      return Err(kernel::XResultError(kernel::X_ERROR_ACCESS_DENIED));
    }

    std::error_code ec2;
    bool header_removed = std::filesystem::remove(header_path, ec2);
    std::filesystem::remove(manifest_path, ec2);

    std::vector<EnableEntry>& entries = LoadEnableEntriesLocked();
    const std::string file_name = data.GetFileName();
    if (std::erase_if(entries, [&](const EnableEntry& entry) {
          return entry.title_id == title_id && entry.content_type == data.content_type &&
                 entry.file_name == file_name;
        }) != 0) {
      SaveEnableEntriesLocked();
    }

    if (dir_removed == 0 && !header_removed) {
      return Err(kernel::XResultError(kernel::X_ERROR_FILE_NOT_FOUND));
    }
  }
  NotifyContentChanged();
  return Ok();
}

std::filesystem::path ContentManager::ResolveGameUserContentPath() {
  auto title_id = std::format("{:08X}", this->GetTitleID());
  auto user_name = rex::string::to_path(user_profile_.GetName());

  return root_path_ / title_id / kGameUserContentDirName / user_name;
}

std::unique_ptr<ContentPackage> ContentManager::DetachPackage(const std::string_view root_name) {
  std::lock_guard lock(mutex_);
  auto it = open_packages_.find(string::StringKeyIgnoreCase(root_name));
  if (it == open_packages_.end()) {
    return nullptr;
  }
  std::unique_ptr<ContentPackage> package = std::move(it->second);
  open_packages_.erase(it);
  return package;
}

bool ContentManager::IsContentOpen(const kernel::XCONTENT_AGGREGATE_DATA& data) const {
  return std::any_of(open_packages_.cbegin(), open_packages_.cend(), [&data](const auto& content) {
    return data == content.second->GetPackageContentData();
  });
}

void ContentManager::CloseOpenedFilesFromContent(const std::string_view root_name) {
  const std::optional<std::string> resolved_path =
      title_.file_system.FindLink(std::string(root_name) + ':');
  if (!resolved_path || resolved_path->empty()) {
    return;
  }

  const auto is_separator = [](char c) { return c == '\\' || c == '/'; };
  const std::string_view root = *resolved_path;
  const std::vector<kernel::Pinned<kernel::IOpenedFile>> all_files_handles =
      title_.objects.All<kernel::IOpenedFile>();
  for (const kernel::Pinned<kernel::IOpenedFile>& file : all_files_handles) {
    const std::string file_path = file->GetAbsolutePath();
    if (!rex::string::utf8_starts_with_case(file_path, root)) {
      continue;
    }
    const std::string_view rest = std::string_view(file_path).substr(root.size());
    if (rest.empty() || is_separator(rest.front()) || is_separator(root.back())) {
      if (file.GetHandle()) {
        kernel::CloseOwned(title_.objects, file.GetHandle());
      }
    }
  }
}

Result<u32> ContentManager::GetContentDeviceID(const std::string_view root_name) const {
  std::lock_guard lock(mutex_);
  auto it = open_packages_.find(string::StringKeyIgnoreCase(root_name));
  if (it == open_packages_.end()) {
    return Err<u32>(kernel::XResultError(kernel::X_ERROR_FILE_NOT_FOUND));
  }
  return it->second->GetPackageContentData().device_id;
}

u32 ContentManager::GetTitleID() const {
  auto module =
      title_.objects.Get<kernel::ILoadedModule>(title_.modules.GetExecutable().value_or(0));
  if (!module) {
    return 0;
  }

  kernel::XEXOptExecutionInfo* exec_info = 0;
  module->OptHeader(kernel::kXEXHeaderExecutionInfo, &exec_info);

  if (exec_info) {
    return exec_info->title_id;
  }

  return 0;
}

std::unique_ptr<rex::filesystem::IXDBFTitleData> ContentManager::GetTitleXDBF() const {
  auto module =
      title_.objects.Get<kernel::ILoadedModule>(title_.modules.GetExecutable().value_or(0));
  if (!module) {
    return title_.file_system_factory.OpenXDBF(nullptr, 0);
  }
  return GetModuleXDBF(*module);
}

std::unique_ptr<rex::filesystem::IXDBFTitleData> ContentManager::GetModuleXDBF(
    const kernel::ILoadedModule& exec_module) const {
  u32 resource_data = 0;
  u32 resource_size = 0;
  if (kernel::XSUCCEEDED(exec_module.GetSection(std::format("{:08X}", exec_module.GetTitleID()),
                                                &resource_data, &resource_size))) {
    return title_.file_system_factory.OpenXDBF(title_.membase.TranslateVirtual(resource_data),
                                               resource_size);
  }
  return title_.file_system_factory.OpenXDBF(nullptr, resource_size);
}

}  // namespace rex::xam
