// SPDX-License-Identifier: GPL-2.0-only
#include "check.h"
#include "gpu/xenos/host/graphics_upload_buffer_pool.h"
#include "gpu/xenos/pipeline/render_target/compact_height.h"

#include <stdexcept>

using namespace rb_blitz::test;
namespace {
class Pool final : public rex::gpu::GraphicsUploadBufferPool {
 public:
  explicit Pool(rex::u64 age = 0) : GraphicsUploadBufferPool(64, age) {}
  ~Pool() { ClearCache(); }
  int live = 0;
  void* Allocate(rex::u64 submission, size_t bytes = 64) {
    size_t offset = 0;
    Page* page = Request(submission, bytes, 1, offset);
    if (!page || offset + bytes > page->size) throw std::runtime_error("invalid upload span");
    return page;
  }
  bool ValidTail() const {
    const Page* tail = writable_first_;
    while (tail && tail->next) tail = tail->next;
    return tail == writable_last_;
  }
 protected:
  struct CountedPage : Page {
    explicit CountedPage(int& count) : count(count) { ++count; }
    ~CountedPage() override { --count; }
    int& count;
  };
  std::unique_ptr<Page> CreatePageImplementation() override {
    return std::make_unique<CountedPage>(live);
  }
};
}

int main() {
  BeginCase("multisampled attachment height covers the scissor and complete EDRAM owner rows");
  {
    using rex::gpu::AttachmentDrawHeight;
    using rex::gpu::CompactAttachmentHeight;
    using rex::gpu::CompactAttachmentOwnerHeight;
    using rex::xenos::MSAASamples;
    constexpr rex::u32 pitch = 6;
    const auto full = CompactAttachmentOwnerHeight(rex::xenos::kEDRAMTileCount, pitch,
                                                   MSAASamples::k2X);
    CHECK_EQ(full, 2736u);
    CHECK_EQ(CompactAttachmentOwnerHeight(270, pitch, MSAASamples::k2X), 360u);
    const auto owner = CompactAttachmentOwnerHeight(271, pitch, MSAASamples::k4X);
    CHECK_EQ(owner, 368u);
    const auto raster = AttachmentDrawHeight(120, 258, full);
    const auto height = CompactAttachmentHeight(full, std::max(owner, raster));
    CHECK_EQ(height, 384u);
    CHECK_EQ(CompactAttachmentHeight(full, 385, height, /*promote_to_full=*/false), 512u);
    CHECK_EQ(CompactAttachmentHeight(full, full, height, /*promote_to_full=*/false), full);
  }
  BeginCase("resize preparation projects native attachment heights");
  {
    using rex::gpu::ResizeAttachmentHeight;
    CHECK_EQ(ResizeAttachmentHeight(2736, 2736, 2736, 480, 510), 2736u);
    CHECK_EQ(ResizeAttachmentHeight(2736, 2736, 3280, 510, 480), 3280u);
    CHECK_EQ(ResizeAttachmentHeight(512, 2736, 2736, 480, 540), 640u);
    CHECK_EQ(ResizeAttachmentHeight(640, 2736, 2736, 480, 360), 512u);
  }
  BeginCase("default pools retain their reusable peak capacity");
  {
    Pool pool;
    for (int i = 0; i < 20; ++i) pool.Allocate(i + 1);
    pool.Reclaim(1000);
    CHECK_EQ(pool.live, 20);
    CHECK_TRUE(pool.ValidTail());
  }
  BeginCase("pressure releases old completed spare pages and leaves pending pages alone");
  {
    Pool pool;
    for (int i = 1; i <= 4; ++i) pool.Allocate(i);
    auto* current = pool.Allocate(5, 1);
    pool.Reclaim(3);
    CHECK_EQ(pool.ReleaseIdlePages(1), 64);
    CHECK_EQ(pool.live, 4);
    CHECK_EQ(pool.ReleaseIdlePages(3), 128);
    CHECK_EQ(pool.ReleaseIdlePages(5), 0);
    CHECK_EQ(pool.live, 2);
    CHECK_TRUE(pool.Allocate(5, 1) == current);
    CHECK_TRUE(pool.ValidTail());
    pool.Reclaim(4);
    CHECK_EQ(pool.ReleaseIdlePages(4), 64);
    CHECK_EQ(pool.live, 1);
    CHECK_TRUE(pool.ValidTail());
  }
  BeginCase("idle pages retire only after their completion age and preserve the current page");
  {
    Pool pool(120);
    for (int i = 0; i < 20; ++i) pool.Allocate(1);
    auto* current = pool.Allocate(500, 1);
    CHECK_EQ(pool.live, 21);
    pool.Reclaim(1);
    pool.Reclaim(120);
    CHECK_EQ(pool.live, 21);
    pool.Reclaim(121);
    CHECK_EQ(pool.live, 1);
    CHECK_TRUE(pool.Allocate(500, 1) == current);
    CHECK_TRUE(pool.ValidTail());
    pool.Allocate(501);
    CHECK_EQ(pool.live, 2);
    pool.Reclaim(620);
    CHECK_EQ(pool.live, 1);
    CHECK_TRUE(pool.ValidTail());
    pool.ClearCache();
    CHECK_EQ(pool.live, 0);
    CHECK_TRUE(pool.ValidTail());
  }
  BeginCase("pending pages and recent completed pages remain usable");
  {
    Pool pool(10);
    pool.Allocate(1);
    pool.Allocate(50);
    pool.Allocate(100);
    pool.Reclaim(1);
    pool.Reclaim(11);
    CHECK_EQ(pool.live, 2);
    pool.Reclaim(59);
    CHECK_EQ(pool.live, 2);
    pool.Reclaim(60);
    CHECK_EQ(pool.live, 1);
    CHECK_TRUE(pool.ValidTail());
    pool.Allocate(101);
    pool.Reclaim(101);
    pool.Allocate(102);
    CHECK_TRUE(pool.ValidTail());
  }
  return Finish();
}
