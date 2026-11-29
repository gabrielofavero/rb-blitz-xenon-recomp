// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <cstddef>
#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace rb_blitz::fs {

struct NativeSongPkgEntry {
  std::string name;
  uint64_t size = 0;

 private:
  friend class NativeSongPkg;
  size_t index_ = 0;
  uint64_t offset_ = 0;
};

// Read-only view of the PS3 package container. Inner song assets retain their
// original bytes, including any EDAT or MOGG protection.
class NativeSongPkg {
 public:
  static std::optional<NativeSongPkg> Open(const std::filesystem::path& path,
                                            std::string& error, std::stop_token stop = {});
  ~NativeSongPkg();
  NativeSongPkg(NativeSongPkg&&) noexcept;
  NativeSongPkg& operator=(NativeSongPkg&&) noexcept;

  std::string_view content_id() const { return content_id_; }
  bool finalized() const { return finalized_; }
  const std::array<uint8_t, 20>& index_digest() const { return index_digest_; }
  std::span<const NativeSongPkgEntry> entries() const { return entries_; }

  // Entries passed to Read and Stage must belong to this view.
  bool Read(const NativeSongPkgEntry& entry, uint64_t offset, std::span<uint8_t> destination,
            std::string& error);
  // Writes to a new file in caller-owned staging. On failure, removes the partial file.
  bool Stage(const NativeSongPkgEntry& entry, const std::filesystem::path& destination,
             std::string& error, std::stop_token stop = {});

 private:
  NativeSongPkg();
  const NativeSongPkgEntry* CheckedEntry(const NativeSongPkgEntry& entry) const;

  struct Input;
  std::unique_ptr<Input> input_;
  std::vector<NativeSongPkgEntry> entries_;
  std::array<uint8_t, 20> index_digest_{};
  std::string content_id_;
  bool finalized_ = false;
};

}  // namespace rb_blitz::fs
