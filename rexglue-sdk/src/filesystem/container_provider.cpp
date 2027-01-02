#include "filesystem/container_provider.h"

#include <format>

#include <rex/types.h>
#include <rex/filesystem/file_system_error.h>
#include <rex/filesystem/file_stat.h>
#include <rex/filesystem/file_open.h>
#include <rex/filesystem/mount.h>
#include <rex/result.h>
#include <rex/math.h>
#include <rex/string/text.h>
#include <rex/string/path.h>
#include <rex/platform.h>

#if REX_PLATFORM_WIN32
#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <optional>
#include <thread>

#include <rex/diagnostics/compile_trace.h>
#include <rex/platform/thread.h>
#endif

namespace rex::filesystem {

#if REX_PLATFORM_WIN32
// A single worker reads ahead on the mapped STFS stream. A cold miss still
// uses the original read path and never waits for the worker or changes file state.
class ContainerReadAhead {
 public:
  static constexpr size_t kWindowBytes = 1_MiB;
  static constexpr size_t kSequentialBytes = 64_KiB;

  ContainerReadAhead() : worker_([this](std::stop_token stop) { Run(stop); }) {}

  bool Copy(const ContainerProvider& provider, const ContainerNode& node, u64 offset,
            std::span<u8> destination) {
    std::lock_guard lock(mutex_);
    for (const auto& window : windows_) {
      if (!window.range.Matches(provider, node) || offset < window.range.offset) continue;
      const u64 skip = offset - window.range.offset;
      if (skip <= window.size && destination.size() <= window.size - skip) {
        std::memcpy(destination.data(), window.bytes.get() + skip, destination.size());
        return true;
      }
    }
    return false;
  }

  void Schedule(ContainerProvider& provider, const ContainerNode& node, u64 consumed) {
    std::lock_guard lock(mutex_);
    u64 start = consumed;
    for (const auto& window : windows_) {
      if (!window.range.Matches(provider, node) || consumed < window.range.offset) continue;
      const u64 end = window.range.offset + window.size;
      if (consumed <= end) start = std::max(start, end);
    }
    if (start - consumed >= kWindowBytes / 2 || start >= node.info.size) return;
    if (request_ && request_->Matches(provider, node) && start >= request_->offset &&
        start - request_->offset < kWindowBytes) return;

    request_ = Range{provider.weak_from_this(), &node, start};
    ++revision_;
    changed_.notify_one();
  }

 private:
  struct Range {
    std::weak_ptr<Provider> owner;
    const ContainerNode* node = nullptr;
    u64 offset = 0;

    bool Matches(const ContainerProvider& provider, const ContainerNode& candidate) const {
      return node == &candidate && owner.lock().get() == &provider;
    }
  };

  struct Window {
    Range range;
    std::unique_ptr<u8[]> bytes;
    size_t size = 0;
  };

  void Run(std::stop_token stop) {
    platform::SetCurrentThreadName("STFS read-ahead");
    platform::SetCurrentThreadPriority(platform::ThreadPriority::kBelowNormal);
    std::unique_ptr<u8[]> buffer;
    std::unique_lock lock(mutex_);
    while (changed_.wait(lock, stop, [&] { return request_.has_value(); })) {
      if (stop.stop_requested()) break;
      const Range range = *request_;
      const u64 revision = revision_;
      lock.unlock();
      size_t size = 0;
      if (const auto owner = range.owner.lock()) {
        const auto& container = static_cast<const ContainerProvider&>(*owner).GetContainer();
        try {
          if (!buffer) buffer = std::make_unique_for_overwrite<u8[]>(kWindowBytes);
          if (const auto read = container.Read(*range.node, range.offset, {buffer.get(), kWindowBytes}))
            size = *read;
        } catch (const std::bad_alloc&) {
          // Speculative reads can be dropped under memory pressure.
        }
      }
      lock.lock();
      if (revision != revision_) continue;
      request_.reset();
      if (size) {
        Window& slot = windows_[next_window_];
        slot.range = range;
        slot.size = size;
        slot.bytes.swap(buffer);
        next_window_ = (next_window_ + 1) % windows_.size();
      }
    }
  }

  std::mutex mutex_;
  std::condition_variable_any changed_;
  std::optional<Range> request_;
  u64 revision_ = 0;
  std::array<Window, 2> windows_;
  size_t next_window_ = 0;
  std::jthread worker_;
};

std::shared_ptr<ContainerReadAhead> CreateContainerReadAhead() {
  try {
    return std::make_shared<ContainerReadAhead>();
  } catch (const std::system_error&) {
    return {};
  } catch (const std::bad_alloc&) {
    return {};
  }
}
#endif

namespace {

constexpr u32 kPackageSectorsPerUnit = 8;

class ContainerStream final : public NodeStream {
 public:
  ContainerStream(ContainerProvider& provider, const ContainerNode& node)
      : provider_(provider), node_(node) {}

  [[nodiscard]] Result<size_t> Read(std::span<u8> buffer, u64 offset) override {
    const auto& container = provider_.GetContainer();
#if REX_PLATFORM_WIN32
    if (!buffer.empty() && offset < node_.info.size &&
        node_.info.size > ContainerReadAhead::kWindowBytes) {
      const size_t length = std::min<u64>(buffer.size(), node_.info.size - offset);
      if (ObserveRead(offset, length)) {
        if (const auto read_ahead = provider_.GetReadAhead()) {
          const bool cached = read_ahead->Copy(provider_, node_, offset, buffer.first(length));
          if (cached && diagnostics::compile_trace::Enabled() &&
              !reported_cache_hit_.exchange(true, std::memory_order_relaxed)) {
            REXFS_INFO("STFS read-ahead served '{}' from the background cache", node_.info.name);
          }
          auto result = cached ? Result<size_t>(length) : container.Read(node_, offset, buffer);
          // Start a new speculative read only after servicing the current request.
          if (result && *result == length) read_ahead->Schedule(provider_, node_, offset + length);
          return result;
        }
      }
    }
#endif
    return container.Read(node_, offset, buffer);
  }

  [[nodiscard]] Result<std::span<const u8>> View() override {
    const std::span<const u8> bytes = provider_.GetContainer().View(node_);
    if (bytes.empty() && node_.info.size != 0) {
      return Err<std::span<const u8>>(BuildError(
          FileSystemError::kUnsupported, std::format("'{}' is not 1 extent", node_.info.name)));
    }
    return bytes;
  }

 private:
  ContainerProvider& provider_;
  const ContainerNode& node_;
#if REX_PLATFORM_WIN32
  bool ObserveRead(u64 offset, size_t length) {
    std::lock_guard lock(sequence_mutex_);
    if (offset != next_read_offset_) sequential_bytes_ = 0;
    sequential_bytes_ += length;
    next_read_offset_ = offset + length;
    return sequential_bytes_ >= ContainerReadAhead::kSequentialBytes;
  }

  std::mutex sequence_mutex_;
  u64 next_read_offset_ = 0;
  u64 sequential_bytes_ = 0;
  std::atomic<bool> reported_cache_hit_{false};
#endif
};

bool TypeMatches(ProviderType type, ContainerType found) {
  if (type == ProviderType::kDiscImage) {
    return found == ContainerType::kGDFX;
  }
  return found == ContainerType::kSTFS || found == ContainerType::kSVOD;
}

MountEntry MakeReadOnly(MountEntry entry) {
  entry.flags &= ~MountFlags::kWritable;
  return entry;
}

}  // namespace

ContainerProvider::ContainerProvider(Key, MountEntry entry, Container container)
    : Provider(MakeReadOnly(std::move(entry))), container_(std::move(container)) {}

Result<std::unique_ptr<Provider>> ContainerProvider::Create(const MountEntry& entry) {
  REX_TRY(Container container, Container::Open(entry.source,
                                               HasFlags(entry.flags, MountFlags::kMetadataScan)));
  if (!TypeMatches(entry.type, container.GetType())) {
    return Err<std::unique_ptr<Provider>>(
        BuildError(FileSystemError::kCorrupt,
                   std::format("'{}' does not hold the container type mount '{}' names",
                               string::PathToUTF8(entry.source), entry.path)));
  }
  auto provider = std::make_unique<ContainerProvider>(Key{}, entry, std::move(container));
  auto root = std::make_unique<ContainerProviderNode>(*provider, nullptr, std::string(),
                                                      provider->container_.GetRoot());
  provider->Build(*root, provider->container_.GetRoot());
  provider->root_ = std::move(root);
  return std::unique_ptr<Provider>(std::move(provider));
}

void ContainerProvider::Build(Node& parent, const ContainerNode& source) {
  const std::span<const ContainerNode> nodes = container_.GetNodes();
  for (u32 index : source.children) {
    const ContainerNode& child_source = nodes[index];
    Node* child = parent.AddChild(std::make_unique<ContainerProviderNode>(
        *this, &parent, string::utf8_join_guest_paths(parent.GetPath(), child_source.info.name),
        child_source));
    if (!child_source.children.empty()) {
      Build(*child, child_source);
    }
  }
}

VolumeStat ContainerProvider::GetVolume() const {
  if (container_.GetType() == ContainerType::kGDFX) {
    return {
        "GDFX",         0, 255, static_cast<u32>(container_.GetTotalSize() / kBytesPerSector), 0, 1,
        kBytesPerSector};
  }
  const XContentPackageHeader& header = *container_.GetHeader();
  const auto& metadata = header.metadata;
  u32 total_units = 0;
  u32 available_units = 0;
  if (container_.GetType() == ContainerType::kSTFS) {
    const auto& descriptor = metadata.volume_descriptor.stfs;
    const u32 total_blocks = memory::load<be_u32>(&descriptor.total_block_count);
    const u32 free_blocks = memory::load<be_u32>(&descriptor.free_block_count);
    total_units = total_blocks;
    if (!descriptor.flags.bits.read_only_format) {
      available_units = kSTFSMaxBlocks - (total_blocks - free_blocks);
    }
  } else {
    const u32 header_size = memory::load<be_u32>(&header.header.header_size);
    const u64 header_bytes = header_size ? RoundUpNonZero(u64{header_size}, u64{kSTFSBlockSize})
                                         : u64{sizeof(XContentPackageHeader)};
    const u64 data_size = container_.GetTotalSize() - header_bytes;
    total_units = static_cast<u32>(data_size / kPackageSectorsPerUnit / kBytesPerSector);
  }
  return {"STFS", 0, 40, total_units, available_units, kPackageSectorsPerUnit, kBytesPerSector};
}

ContainerProviderNode::ContainerProviderNode(ContainerProvider& provider, Node* parent,
                                             std::string path, const ContainerNode& source)
    : Node(provider, parent, std::move(path)), source_(source) {
  info_.attributes = source.info.attributes;
  info_.size = source.info.size;
  info_.allocation_size = source.info.allocation_size;
  info_.create_time = source.info.create_time;
  info_.access_time = source.info.access_time;
  info_.write_time = source.info.write_time;
}

Result<std::unique_ptr<NodeStream>> ContainerProviderNode::Open(Access access) {
  (void)access;
  auto& provider = static_cast<ContainerProvider&>(GetProvider());
  return std::unique_ptr<NodeStream>(std::make_unique<ContainerStream>(provider, source_));
}

}  // namespace rex::filesystem
