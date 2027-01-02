// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <functional>
#include <span>
#include <vector>

#include <rex/filesystem/file_stat.h>
#include <rex/result.h>
#include <rex/types.h>

namespace rex::filesystem {

/** One exact provider node. Duplicate names retain distinct indices and byte sources. */
struct MountValidationNode {
  FileStat info;
  size_t parent = 0; /**< Root is index 0 and its own parent. */
  std::vector<size_t> children;
};

/** Callback-only read access to a provider before it enters the guest mount table.
 * The view, nodes and their indices must not be retained after the callback returns.
 * Read uses node identity and never resolves a duplicate by its path.
 */
class IMountValidationView {
 public:
  virtual ~IMountValidationView() = default;
  [[nodiscard]] virtual std::span<const MountValidationNode> GetNodes() const = 0;
  [[nodiscard]] virtual Result<size_t> Read(size_t node, u64 offset, std::span<u8> buffer) const = 0;
  /** Serve a same-size, validated copy from this read-only node. The source is unchanged.
   * Unsupported providers must refuse the replacement. */
  [[nodiscard]] virtual bool SetReadOnlyCopy(size_t, std::span<const u8>) const {
    return false;
  }
};

/** Synchronous, read-only validation. A refusal leaves no guest mount or link.
 * Callbacks must not reenter the mount table or retain the view.
 */
using MountValidator = std::function<Result<void>(const IMountValidationView&)>;

}  // namespace rex::filesystem
