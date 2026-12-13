// SPDX-License-Identifier: GPL-2.0-only
#include "import_session.h"

#include <algorithm>
#include <fstream>
#include <iomanip>
#include <set>
#include <sstream>
#include <stdexcept>

#include "util.h"
#include "util/sha256.h"

namespace rb_blitz::installer::ios {
namespace {
namespace fs = std::filesystem;
using namespace portable;
const std::vector<std::string> kGameRoles{"entrypoint", "archive-header", "archive-data"};
const std::vector<std::string> kUltimateRoles{"ultimate-archive-header", "ultimate-archive-data"};
constexpr std::size_t kMaximumEntries = 4096;
constexpr std::uint64_t kMaximumMarkerSize = 1024 * 1024;

ImportCallbacks WithPhaseCancellation(const ImportCallbacks& callbacks) {
  auto guarded = callbacks;
  guarded.continue_at = [cancelled = callbacks.cancelled, continued = callbacks.continue_at](ImportPhase phase) {
    return (!cancelled || !cancelled()) && (!continued || continued(phase));
  };
  return guarded;
}

struct Snapshot {
  std::string path;
  std::uint64_t size = 0;
  std::string sha256;
};

bool IsHash(std::string_view hash) {
  return hash.size() == 64 && std::all_of(hash.begin(), hash.end(), [](char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
  });
}

bool ReadMarker(const fs::path& path, std::string_view marker_magic, UltimateChoice* choice,
                std::vector<Snapshot>* files, std::string* error) {
  std::error_code code;
  const auto status = fs::symlink_status(path, code);
  if (code || !fs::is_regular_file(status) || fs::file_size(path, code) > kMaximumMarkerSize || code) {
    SetError(error, "Complete the first-run game setup"); return false;
  }
  std::ifstream in(path, std::ios::binary);
  std::string magic, selected;
  unsigned version = 0;
  std::size_t count = 0;
  if (!(in >> magic >> version >> selected >> count) || magic != marker_magic ||
      version != 1 || count > kMaximumEntries ||
      (selected != "skip" && selected != "local" && selected != "download") ||
      ((selected == "skip") != (count == 0))) {
    SetError(error, "The first-run setup record is invalid"); return false;
  }
  *choice = selected == "skip" ? UltimateChoice::kSkip :
            selected == "local" ? UltimateChoice::kLocal : UltimateChoice::kDownload;
  std::set<std::string> seen;
  files->clear();
  for (std::size_t index = 0; index < count; ++index) {
    Snapshot item;
    if (!(in >> item.sha256 >> item.size >> std::quoted(item.path)) || !IsHash(item.sha256) ||
        SafeRelativePath(item.path, nullptr).empty() || !seen.insert(item.path).second ||
        EqualsIgnoreCase(fs::path(item.path).filename().string(), "default.xex")) {
      SetError(error, "The first-run setup file record is invalid"); return false;
    }
    files->push_back(std::move(item));
  }
  in >> std::ws;
  if (!in.eof()) { SetError(error, "The first-run setup record has unexpected content"); return false; }
  return true;
}

bool WriteMarker(const fs::path& root, const ImportSessionConfig& config, UltimateChoice choice,
                 const std::vector<Snapshot>& files, std::string* error) {
  std::ostringstream text;
  text << config.marker_magic << " 1\n"
       << (choice == UltimateChoice::kSkip ? "skip" :
           choice == UltimateChoice::kLocal ? "local" : "download")
       << ' ' << files.size() << '\n';
  for (const auto& file : files)
    text << file.sha256 << ' ' << file.size << ' ' << std::quoted(file.path) << '\n';
  if (text.str().size() > kMaximumMarkerSize) {
    SetError(error, "The imported file record is too large"); return false;
  }
  const fs::path temporary = root / (config.marker_name + ".tmp");
  {
    std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
    out << text.str();
    out.flush();
    out.close();
    if (!out) {
      RemoveFile(temporary, nullptr);
      SetError(error, "Cannot save the first-run setup record"); return false;
    }
  }
  std::error_code code;
  fs::rename(temporary, root / config.marker_name, code);
  if (code) {
    RemoveFile(temporary, nullptr);
    SetError(error, S("Cannot finish first-run setup: ", code.message())); return false;
  }
  return true;
}

bool CaptureUltimate(const fs::path& root, std::vector<Snapshot>* files,
                     const ImportCallbacks& callbacks, std::string* error) {
  std::error_code code;
  files->clear();
  for (fs::recursive_directory_iterator it(root, code), end;
       !code && it != end; it.increment(code)) {
    if (callbacks.cancelled && callbacks.cancelled()) {
      SetError(error, std::string(callbacks.Text("recomp.setup.game_setup_canceled", "Game setup canceled"))); return false;
    }
    const auto status = it->symlink_status(code);
    if (code) break;
    if (fs::is_symlink(status) || (!fs::is_regular_file(status) && !fs::is_directory(status))) {
      SetError(error, "Linked or special Ultimate files are not supported"); return false;
    }
    if (fs::is_directory(status)) continue;
    if (EqualsIgnoreCase(it->path().filename().string(), "default.xex")) {
      SetError(error, "Ultimate must not replace the retail game executable"); return false;
    }
    if (files->size() >= kMaximumEntries) {
      SetError(error, "The Ultimate file count exceeds the setup limit"); return false;
    }
    Snapshot file;
    file.path = it->path().lexically_relative(root).generic_string();
    file.size = it->file_size(code);
    if (code) break;
    file.sha256 = rb_blitz::util::HashFileHex(it->path(), nullptr, code);
    if (code) break;
    files->push_back(std::move(file));
  }
  if (code) { SetError(error, S("Cannot check Ultimate files: ", code.message())); return false; }
  std::sort(files->begin(), files->end(), [](const auto& a, const auto& b) { return a.path < b.path; });
  return true;
}

fingerprint::GameFingerprint SnapshotFingerprint(const std::vector<Snapshot>& files,
    const fingerprint::GameFingerprint& supported) {
  fingerprint::GameFingerprint result;
  result.schema_version = 1;
  for (const auto& item : files) {
    std::string role = "snapshot-" + std::to_string(result.files.size());
    for (const auto& required : kUltimateRoles) {
      const auto* expected = fingerprint::FindByRole(supported, required);
      if (expected && expected->path == item.path) role = required;
    }
    result.files.push_back({role, item.path, item.size, item.sha256});
  }
  return result;
}

bool CheckUltimateFileSet(const fs::path& root, const std::vector<Snapshot>& files,
                          std::string* error) {
  std::set<std::string> expected;
  for (const auto& file : files) expected.insert(file.path);
  std::error_code code;
  std::size_t count = 0;
  for (fs::recursive_directory_iterator it(root, code), end;
       !code && it != end; it.increment(code)) {
    const auto status = it->symlink_status(code);
    if (code) break;
    if (fs::is_directory(status)) continue;
    if (!fs::is_regular_file(status) ||
        !expected.contains(it->path().lexically_relative(root).generic_string())) {
      SetError(error, "The imported Ultimate file set changed; import it again"); return false;
    }
    ++count;
  }
  if (code || count != files.size()) {
    SetError(error, "The imported Ultimate file set is incomplete; import it again"); return false;
  }
  return true;
}

bool VerifySnapshot(const fs::path& root, const std::vector<Snapshot>& files,
                    const fingerprint::GameFingerprint& supported, std::string* error) {
  const auto snapshot = SnapshotFingerprint(files, supported);
  for (const auto& role : kUltimateRoles) {
    const auto* required = fingerprint::FindByRole(snapshot, role);
    if (!required || required->size == 0) {
      SetError(error, "The first-run setup record is missing Ultimate archives"); return false;
    }
  }
  if (!CheckUltimateFileSet(root, files, error)) return false;
  // VerifyTree checks every recorded role when supplied an empty role list.
  return VerifyTree(root, snapshot, {}, nullptr, error);
}

bool CheckCachedSizes(const fs::path& root, const fingerprint::GameFingerprint& print,
                      const std::vector<std::string>& roles) {
  std::error_code code;
  if (!fs::is_directory(fs::symlink_status(root, code)) || code) return false;
  for (const auto& role : roles) {
    const auto* file = fingerprint::FindByRole(print, role);
    if (!file || file->size == 0) return false;
    const auto relative = SafeRelativePath(file->path, nullptr);
    if (relative.empty()) return false;
    for (auto parent = relative.parent_path(); !parent.empty(); parent = parent.parent_path()) {
      if (!fs::is_directory(fs::symlink_status(root / parent, code)) || code) return false;
    }
    const auto path = root / relative;
    if (!fs::is_regular_file(fs::symlink_status(path, code)) || code ||
        fs::file_size(path, code) != file->size || code) return false;
  }
  return true;
}

void AppendIdentity(std::ostream& out, const VerifiedFileIdentity& identity) {
  out << identity.device << ' ' << identity.inode << ' ' << identity.size << ' '
      << identity.modified_seconds << ' ' << identity.modified_nanoseconds << ' '
      << identity.changed_seconds << ' ' << identity.changed_nanoseconds << '\n';
}

std::optional<std::string> ObserveFingerprint(const fs::path& root,
    const ImportSessionConfig& config, const fingerprint::GameFingerprint& print,
    const std::vector<std::string>& roles) {
  if (!config.verified_file_identity || print.files.empty()) return std::nullopt;
  std::error_code code;
  if (!fs::is_directory(fs::symlink_status(root, code)) || code) return std::nullopt;
  std::ostringstream record;
  const auto append = [&](const fingerprint::FileFingerprint& file) {
    const auto relative = SafeRelativePath(file.path, nullptr);
    if (relative.empty()) return false;
    for (auto parent = relative.parent_path(); !parent.empty(); parent = parent.parent_path()) {
      if (!fs::is_directory(fs::symlink_status(root / parent, code)) || code) return false;
    }
    const auto identity = config.verified_file_identity(root / relative);
    if (!identity || identity->size != file.size) return false;
    record << std::quoted(file.role) << ' ' << std::quoted(file.path) << ' '
           << file.sha256 << ' ';
    AppendIdentity(record, *identity);
    return true;
  };
  if (roles.empty()) {
    for (const auto& file : print.files) {
      if (!append(file)) return std::nullopt;
    }
  } else {
    for (const auto& role : roles) {
      const auto* file = fingerprint::FindByRole(print, role);
      if (!file || !append(*file)) return std::nullopt;
    }
  }
  return rb_blitz::util::HashHex(record.str());
}

std::optional<std::string> ObserveUltimate(const fs::path& game,
    const ImportSessionConfig& config, UltimateChoice choice, const std::vector<Snapshot>& files) {
  if (!config.verified_file_identity) return std::nullopt;
  if (choice == UltimateChoice::kSkip) return "skip";
  const auto root = game / "ultimate";
  auto evidence = ObserveFingerprint(root, config, SnapshotFingerprint(files, config.ultimate.fingerprint), {});
  if (!evidence || !CheckUltimateFileSet(root, files, nullptr)) return std::nullopt;
  return evidence;
}

fs::path VerificationRecordPath(const fs::path& game, const ImportSessionConfig& config) {
  return game / (config.marker_name + ".verified");
}

void InvalidateVerificationRecord(const fs::path& game, const ImportSessionConfig& config) {
  if (!config.verified_file_identity) return;
  std::error_code code;
  if (!fs::is_directory(fs::symlink_status(game, code)) || code) return;
  fs::remove(VerificationRecordPath(game, config), code);
}

std::string VerificationRecord(const ImportSessionConfig& config,
    const VerifiedFileIdentity& marker, UltimateChoice choice, const std::string& retail,
    const std::string& ultimate) {
  std::ostringstream record;
  record << config.marker_magic << "-verified 1\n" << static_cast<int>(choice) << '\n';
  AppendIdentity(record, marker);
  record << retail << '\n' << ultimate << '\n';
  return record.str();
}

void SaveVerificationRecord(const fs::path& game, const ImportSessionConfig& config,
    UltimateChoice choice, const std::vector<Snapshot>& files,
    const std::optional<std::string>& verified_retail,
    const std::optional<std::string>& verified_ultimate) {
  if (!verified_retail || !verified_ultimate) return;
  // Publish only if the identities captured before SHA-256 still describe the
  // verified files. A concurrent or interrupted replacement stays a miss.
  const auto marker = config.verified_file_identity(game / config.marker_name);
  if (!marker || verified_retail != ObserveFingerprint(game, config, config.game, kGameRoles) ||
      verified_ultimate != ObserveUltimate(game, config, choice, files)) return;
  const auto path = VerificationRecordPath(game, config);
  const auto temp = game / (config.marker_name + ".verified.tmp");
  std::error_code code;
  fs::remove(temp, code);
  if (code) return;
  if (WriteFileText(temp, VerificationRecord(config, *marker, choice, *verified_retail,
                                             *verified_ultimate), false, nullptr)) {
    fs::rename(temp, path, code);
    if (!code) return;
  }
  fs::remove(temp, code);
}

bool MatchesVerificationRecord(const fs::path& path, const ImportSessionConfig& config,
                               std::string_view expected) {
  const auto identity = config.verified_file_identity(path);
  if (!identity || identity->size != expected.size()) return false;
  std::ifstream in(path, std::ios::binary);
  if (!in) return false;
  std::string actual(expected.size(), '\0');
  return in.read(actual.data(), static_cast<std::streamsize>(actual.size())) &&
         in.peek() == std::char_traits<char>::eof() &&
         actual == expected && config.verified_file_identity(path) == identity;
}
}  // namespace

ImportSessionConfig EmbeddedImportSessionConfig() {
  ImportSessionConfig config;
  std::string error;
  if (!fingerprint::ParseGameFingerprint(EmbeddedGameFingerprints(), &config.game, &error))
    throw std::runtime_error(error);
  config.ultimate = EmbeddedUltimateConfig();
  return config;
}

ImportSession::ImportSession(fs::path game_root, ImportSessionConfig config)
    : game_root_(std::move(game_root)), config_(std::move(config)) {}

bool ImportSession::OpenCached() {
  ready_ = base_ready_ = false;
  choice_ = UltimateChoice::kSkip;
  std::vector<Snapshot> files;
  if (!ReadMarker(game_root_ / config_.marker_name, config_.marker_magic, &choice_, &files, nullptr) ||
      !CheckCachedSizes(game_root_, config_.game, kGameRoles)) return false;
  base_ready_ = true;
  if (choice_ != UltimateChoice::kSkip &&
      !CheckCachedSizes(game_root_ / "ultimate", SnapshotFingerprint(files, config_.ultimate.fingerprint),
                        kUltimateRoles)) return false;
  ready_ = true;
  return true;
}

bool ImportSession::OpenVerified(std::string* error) {
  if (!config_.verified_file_identity || ImportNeedsRecovery(game_root_) ||
      ImportNeedsRecovery(game_root_ / "ultimate")) return Open(error);
  std::error_code code;
  if (!fs::is_directory(fs::symlink_status(game_root_, code)) || code) return Open(error);
  const auto pending = fs::symlink_status(game_root_ / (config_.marker_name + ".tmp"), code);
  if (pending.type() != fs::file_type::not_found ||
      (code && code != std::errc::no_such_file_or_directory)) return Open(error);

  const auto verified_path = VerificationRecordPath(game_root_, config_);
  if (!config_.verified_file_identity(verified_path)) return Open(error);
  const auto marker_path = game_root_ / config_.marker_name;
  const auto marker = config_.verified_file_identity(marker_path);
  UltimateChoice choice;
  std::vector<Snapshot> files;
  if (!marker || !ReadMarker(marker_path, config_.marker_magic, &choice, &files, nullptr)) {
    return Open(error);
  }
  const auto retail = ObserveFingerprint(game_root_, config_, config_.game, kGameRoles);
  const auto ultimate = ObserveUltimate(game_root_, config_, choice, files);
  if (!retail || !ultimate ||
      !MatchesVerificationRecord(verified_path, config_,
                                 VerificationRecord(config_, *marker, choice, *retail, *ultimate)) ||
      config_.verified_file_identity(marker_path) != marker) return Open(error);

  if (error) error->clear();
  choice_ = choice;
  base_ready_ = ready_ = true;
  return true;
}

bool ImportSession::Open(std::string* error) {
  ready_ = base_ready_ = false;
  choice_ = UltimateChoice::kSkip;
  if (error) error->clear();
  if (!RecoverImport(game_root_, config_.game, kGameRoles, error)) return false;
  InvalidateVerificationRecord(game_root_, config_);
  const auto retail = ObserveFingerprint(game_root_, config_, config_.game, kGameRoles);
  if (!VerifyTree(game_root_, config_.game, kGameRoles, nullptr, error)) return false;
  base_ready_ = true;
  std::vector<Snapshot> files;
  if (!ReadMarker(game_root_ / config_.marker_name, config_.marker_magic, &choice_, &files, error)) {
    // An interrupted optional import must not force a second retail import.
    std::string ignored;
    RecoverImport(game_root_ / "ultimate", config_.ultimate.fingerprint, kUltimateRoles, &ignored);
    return false;
  }
  if (choice_ != UltimateChoice::kSkip) {
    const auto snapshot = SnapshotFingerprint(files, config_.ultimate.fingerprint);
    if (!RecoverImport(game_root_ / "ultimate", snapshot, kUltimateRoles, error)) return false;
  }
  const auto ultimate = ObserveUltimate(game_root_, config_, choice_, files);
  if (choice_ != UltimateChoice::kSkip &&
      !VerifySnapshot(game_root_ / "ultimate", files, config_.ultimate.fingerprint, error)) return false;
  RemoveFile(game_root_ / (config_.marker_name + ".tmp"), nullptr);
  SaveVerificationRecord(game_root_, config_, choice_, files, retail, ultimate);
  ready_ = true;
  return true;
}

bool ImportSession::ProbeSource(const fs::path& source, std::string* error) const {
  GameSourcePlan plan;
  return ProbePickedSource([&] { return source; }, config_.game, kGameRoles, {}, &plan, error);
}

bool ImportSession::ImportSource(const fs::path& source, const ImportCallbacks& callbacks,
                                 std::string* error) {
  GameSourcePlan plan;
  if (error) error->clear();
  if (callbacks.cancelled && callbacks.cancelled()) {
    SetError(error, std::string(callbacks.Text("recomp.setup.game_setup_canceled", "Game setup canceled"))); return false;
  }
  if (!ProbePickedSource([&] { return source; }, config_.game, kGameRoles, {}, &plan, error) ||
      !Import(plan, game_root_, config_.game, kGameRoles, {}, WithPhaseCancellation(callbacks), error)) return false;
  base_ready_ = true;
  ready_ = false;
  InvalidateVerificationRecord(game_root_, config_);
  return RemoveFile(game_root_ / config_.marker_name, error);
}

bool ImportSession::Finish(UltimateChoice choice, const fs::path& local_source,
                           const ImportCallbacks& callbacks, std::string* warning,
                           std::string* error) {
  if (warning) warning->clear();
  if (error) error->clear();
  if (callbacks.cancelled && callbacks.cancelled()) {
    SetError(error, std::string(callbacks.Text("recomp.setup.game_setup_canceled", "Game setup canceled"))); return false;
  }
  if (choice != UltimateChoice::kSkip && choice != UltimateChoice::kLocal &&
      choice != UltimateChoice::kDownload) {
    SetError(error, "Choose whether to use Ultimate"); return false;
  }
  const auto retail = ObserveFingerprint(game_root_, config_, config_.game, kGameRoles);
  base_ready_ = VerifyTree(game_root_, config_.game, kGameRoles, nullptr, error);
  if (!base_ready_) { ready_ = false; return false; }
  if (choice == UltimateChoice::kLocal && local_source.empty()) {
    SetError(error, "Choose an Ultimate ZIP or extracted folder"); return false;
  }
  ready_ = false;
  InvalidateVerificationRecord(game_root_, config_);
  if (!RemoveFile(game_root_ / config_.marker_name, error)) return false;
  std::vector<Snapshot> files;
  if (choice == UltimateChoice::kSkip) {
    if (!RemoveTree(game_root_ / "ultimate", error)) return false;
  } else {
    const fs::path source = choice == UltimateChoice::kLocal ? local_source : fs::path{};
    if (!InstallUltimate(source, game_root_, config_.ultimate, WithPhaseCancellation(callbacks), warning, error)) return false;
    // Ultimate enumerates this folder before the host redirects actual captures
    // into Documents/Pictures, so retain the same placeholder as bundled IPAs.
    if (!WriteFileText(game_root_ / "ultimate/screenshots/_keepme", "", false, error) ||
        !CaptureUltimate(game_root_ / "ultimate", &files, callbacks, error)) return false;
  }
  const auto ultimate = ObserveUltimate(game_root_, config_, choice, files);
  if (choice != UltimateChoice::kSkip &&
      !VerifySnapshot(game_root_ / "ultimate", files, config_.ultimate.fingerprint, error)) return false;
  if (callbacks.cancelled && callbacks.cancelled()) {
    SetError(error, std::string(callbacks.Text("recomp.setup.game_setup_canceled", "Game setup canceled"))); return false;
  }
  if (!WriteMarker(game_root_, config_, choice, files, error)) return false;
  SaveVerificationRecord(game_root_, config_, choice, files, retail, ultimate);
  choice_ = choice;
  ready_ = true;
  return true;
}
}  // namespace rb_blitz::installer::ios
