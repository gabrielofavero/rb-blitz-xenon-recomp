#pragma once

#include "filesystem/provider.h"

namespace rex::filesystem {

/** Captures an existing provider and composes a read-only host tree over it.
 * Provider references form an immutable DAG; calls only descend towards older providers.
 */
class OverlayProvider final : public Provider {
 public:
  static Result<std::unique_ptr<Provider>> Create(
      const MountEntry& entry, std::shared_ptr<Provider> base, std::string base_path);
  ~OverlayProvider() override;
  VolumeStat GetVolume() const override;
  Node* Resolve(std::string_view path) override;

  void Observe(std::string_view path, bool open, Access access, FileSystemError error) const;
  Node* Base(std::string_view path) const;
  Node* Source(std::string_view path) const;
  Node* Redirect(std::string_view path) const;
  Node* Backing(std::string_view path) const;
  bool IsRedirected(std::string_view path) const;
  bool HasRedirects() const { return redirect_ && !options_.redirected_paths.empty(); }
  std::vector<std::unique_lock<std::recursive_mutex>> LockBackings() const;
  Node* WriteParent(std::string_view path, std::string_view child) const;

 private:
  OverlayProvider(MountEntry entry, std::shared_ptr<Provider> base, std::string base_path);
  std::shared_ptr<Provider> base_;
  std::shared_ptr<Provider> source_;
  std::shared_ptr<Provider> redirect_;
  std::string base_path_;
  OverlayMountOptions options_;
  Node* anchor_ = nullptr;
};

}  // namespace rex::filesystem
