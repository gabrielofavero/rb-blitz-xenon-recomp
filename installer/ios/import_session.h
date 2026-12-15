// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <cstdint>
#include <functional>
#include <optional>

#include "ultimate_import_core.h"

namespace rb_blitz::installer::ios {

enum class UltimateChoice { kSkip, kLocal, kDownload };
struct VerifiedFileIdentity {
  std::uint64_t device;
  std::uint64_t inode;
  std::uint64_t size;
  std::int64_t modified_seconds;
  std::int64_t modified_nanoseconds;
  std::int64_t changed_seconds;
  std::int64_t changed_nanoseconds;
  friend bool operator==(const VerifiedFileIdentity&, const VerifiedFileIdentity&) = default;
};

struct ImportSessionConfig {
  fingerprint::GameFingerprint game;
  portable::UltimateInstallConfig ultimate;
  std::string marker_name = ".ios-import-v1";
  std::string marker_magic = "rb-blitz-ios-import";
  // Supplies an identity for a regular file, including its metadata change time.
  // Without reliable identities the session always runs full verification.
  std::function<std::optional<VerifiedFileIdentity>(const std::filesystem::path&)>
      verified_file_identity;
};
ImportSessionConfig EmbeddedImportSessionConfig();

// Invoke all operations on a worker, serially. The host owns UIKit, progress,
// cancellation and the game-version preference. Saves never live in this tree.
class ImportSession {
 public:
  explicit ImportSession(std::filesystem::path game_root,
                         ImportSessionConfig config = EmbeddedImportSessionConfig());
  // Recover interrupted transactions and verify cached content. False means
  // setup is required; BaseReady distinguishes the optional-mod step from import.
  bool Open(std::string* error);
  // Reuses a successful verification of this installation if all identities
  // match the committed record. Any mismatch goes through Open.
  bool OpenVerified(std::string* error);
  // Opens a completed installation using the committed record and file sizes.
  // Full verification and transaction recovery remain part of Open and setup.
  bool OpenCached();
  bool ProbeSource(const std::filesystem::path& source, std::string* error) const;
  bool ImportSource(const std::filesystem::path& source,
                    const portable::ImportCallbacks& callbacks, std::string* error);
  bool Finish(UltimateChoice choice, const std::filesystem::path& local_source,
              const portable::ImportCallbacks& callbacks, std::string* warning,
              std::string* error);
  bool BaseReady() const { return base_ready_; }
  bool Ready() const { return ready_; }
  UltimateChoice Choice() const { return choice_; }
  const std::filesystem::path& GameRoot() const { return game_root_; }

 private:
  std::filesystem::path game_root_;
  ImportSessionConfig config_;
  bool base_ready_ = false;
  bool ready_ = false;
  UltimateChoice choice_ = UltimateChoice::kSkip;
};

}  // namespace rb_blitz::installer::ios
