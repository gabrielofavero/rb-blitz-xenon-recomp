#include "rex_test.h"
#include "temp_folder.h"
#include <rex/gpu/native_pipeline_cache.h>
#include <cstring>

using namespace rex::gpu;

REX_TEST_CASE("Native pipeline identities include patched source and driver UUID", "[gpu][native_pipeline_cache]") {
  NativePipelineCacheIdentity first;
  first.backend = GraphicsPreparationBackend::kVulkan;
  first.source_build = "source-a:compiler:platform:Release";
  auto other = first;
  other.source_build = "source-b:compiler:platform:Release";
  CHECK_FALSE(first.SameAs(other)); CHECK(first.Hash() != other.Hash());
  other = first; other.adapter.driver_uuid[5] = 1;
  CHECK_FALSE(first.SameAs(other)); CHECK(first.Hash() != other.Hash());
  other = first; other.adapter.device_uuid[5] = 1;
  CHECK(first.Hash() != other.Hash());
}

REX_TEST_CASE("Native pipeline entries reject reserved fields and empty opaque data", "[gpu][native_pipeline_cache]") {
  const std::vector<rex::u8> payload{1,2,3,4};
  auto bytes = NativePipelineCacheStore::EncodeEntry(42, 7, payload.data(), payload.size());
  std::vector<rex::u8> decoded;
  REQUIRE(NativePipelineCacheStore::DecodeEntry(bytes, 42, 7, decoded));
  NativePipelineCacheEntryHeader header;
  std::memcpy(&header, bytes.data(), sizeof(header));
  header.reserved2 = 1; std::memcpy(bytes.data(), &header, sizeof(header));
  CHECK_FALSE(NativePipelineCacheStore::DecodeEntry(bytes, 42, 7, decoded));
  CHECK(NativePipelineCacheStore::EncodeEntry(42, 7, nullptr, 0).empty());
}

REX_TEST_CASE("Native pipeline entries replace atomically and refuse stale source builds", "[gpu][native_pipeline_cache]") {
  rex::test::TempFolder folder("rex_native_cache_");
  NativePipelineCacheIdentity identity; identity.source_build = "patched-sdk-a";
  NativePipelineCacheStore store;
  REQUIRE(store.Configure(folder.path, identity));
  const std::vector<rex::u8> first{1,2,3}, second{4,5,6,7};
  REQUIRE(store.Stage(1, first.data(), first.size())); REQUIRE(store.Flush() == 1);
  REQUIRE(store.Stage(1, second.data(), second.size())); REQUIRE(store.Flush() == 1);
  std::vector<rex::u8> loaded; REQUIRE(store.Load(1, loaded)); CHECK(loaded == second);
  identity.source_build = "patched-sdk-b";
  REQUIRE(store.Configure(folder.path, identity)); CHECK_FALSE(store.Load(1, loaded));
  REQUIRE(store.Stage(2, first.data(), first.size()));
  store.Reset(); CHECK(store.Flush() == 0); CHECK_FALSE(store.Has(2));
  identity.source_build.clear(); CHECK_FALSE(store.Configure(folder.path, identity));
}
