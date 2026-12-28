// SPDX-License-Identifier: GPL-2.0-only
#include "rex_test.h"
#include "gpu/xenos/host/graphics_upload_buffer_pool.h"
#define CHECK_EQ(actual, expected) CHECK((actual) == (expected))

#include <array>
#include <cstring>
#include "gpu/xenos/pipeline/texture/conversion.h"

namespace {

using rex::gpu::texture_conversion::ConvertNonFloatGuestRange;
using rex::gpu::texture_conversion::IsNonFloat32bpcFormat;
using rex::xenos::Endian;
using rex::xenos::GPUSwap;
using rex::xenos::TextureFormat;

void TestComponents(Endian endian, bool signed_data, bool integer) {
  const std::array<uint32_t, 5> words = {0, 1, 0x7fffffff, 0x80000000, 0xffffffff};
  std::array<uint32_t, 5> source;
  std::array<uint32_t, 7> destination;
  destination.fill(0xdeadbeef);
  for (size_t i = 0; i < words.size(); ++i) source[i] = GPUSwap(words[i], endian);
  ConvertNonFloatGuestRange(reinterpret_cast<const uint8_t*>(source.data()),
      reinterpret_cast<uint8_t*>(destination.data() + 1), sizeof(source),
      endian, signed_data, integer);
  CHECK_EQ(destination.front(), 0xdeadbeef);
  CHECK_EQ(destination.back(), 0xdeadbeef);
  // Explicit float32 boundary values: UNORM/SNORM endpoints and rounded 32-bit integers.
  const std::array<float, 5> expected = integer
      ? (signed_data ? std::array<float, 5>{0, 1, 2147483648.0f, -2147483648.0f, -1}
                     : std::array<float, 5>{0, 1, 2147483648.0f, 2147483648.0f, 4294967296.0f})
      : (signed_data ? std::array<float, 5>{0, 0x1p-31f, 1, -1, -0x1p-31f}
                     : std::array<float, 5>{0, 0x1p-32f, 0.5f, 0.5f, 1});
  for (size_t i = 0; i < words.size(); ++i) {
    const uint32_t bits = GPUSwap(destination[i + 1], endian);
    float value;
    std::memcpy(&value, &bits, sizeof(value));
    CHECK(value == expected[i]);
    CHECK_EQ(source[i], GPUSwap(words[i], endian));
  }
}

void TestOpaqueAlpha() {
  const std::array<uint32_t, 4> source = {0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff};
  std::array<uint32_t, 4> converted = {};
  ConvertNonFloatGuestRange(reinterpret_cast<const uint8_t*>(source.data()),
      reinterpret_cast<uint8_t*>(converted.data()), sizeof(source), Endian::k8in32, false, false);
  for (const auto component : converted) CHECK_EQ(GPUSwap(component, Endian::k8in32), 0x3f800000);
}
}  // namespace

REX_TEST_CASE("Texture conversion preserves component modes and byte orders", "[gpu][texture_conversion]") {
  CHECK(IsNonFloat32bpcFormat(TextureFormat::k_32));
  CHECK(IsNonFloat32bpcFormat(TextureFormat::k_32_32));
  CHECK(IsNonFloat32bpcFormat(TextureFormat::k_32_32_32_32));
  CHECK_FALSE(IsNonFloat32bpcFormat(TextureFormat::k_32_32_32_32_FLOAT));
  CHECK_FALSE(IsNonFloat32bpcFormat(TextureFormat::k_8_8_8_8));
  for (const auto endian : {Endian::kNone, Endian::k8in16, Endian::k8in32, Endian::k16in32}) {
    for (const bool signed_data : {false, true}) {
      for (const bool integer : {false, true}) TestComponents(endian, signed_data, integer);
    }
  }
  TestOpaqueAlpha();

}

namespace {
class UploadPool final : public rex::gpu::GraphicsUploadBufferPool {
 public:
  UploadPool() : GraphicsUploadBufferPool(64) {}
  void Grow(size_t capacity) { page_size_ = capacity; }
  size_t Allocate(rex::u64 submission, size_t bytes) {
    size_t offset = 0;
    auto* page = Request(submission, bytes, 16, offset);
    REQUIRE(page);
    REQUIRE(offset + bytes <= page->size);
    return page->size;
  }
 protected:
  std::unique_ptr<Page> CreatePageImplementation() override { return std::make_unique<Page>(); }
};
}

REX_TEST_CASE("A growing upload pool never places a texture in a reclaimed smaller page", "[gpu][texture_conversion]") {
  UploadPool pool;
  CHECK(pool.Allocate(1,64)==64);
  pool.Grow(128);
  CHECK(pool.Allocate(2,128)==128);
  pool.Reclaim(1);
  CHECK(pool.Allocate(3,128)==128);
  pool.Reclaim(3);
  CHECK(pool.Allocate(4,128)==128);
}
