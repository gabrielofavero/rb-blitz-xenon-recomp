// SPDX-License-Identifier: GPL-2.0-only
#include "platform/xbox_ultimate_download.h"

#include <chrono>
#include <fstream>
#include <string_view>
#include <system_error>

#include <windows.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.Web.Http.Filters.h>
#include <winrt/Windows.Web.Http.Headers.h>
#include <winrt/Windows.Web.Http.h>

#include <rex/utility.h>

#include "config.h"
#include "localization/catalog.h"
#include "util/sha256.h"

namespace rb_blitz::platform::xbox {
namespace {

namespace fs = std::filesystem;
using winrt::Windows::Foundation::AsyncStatus;
using winrt::Windows::Foundation::Uri;
using namespace winrt::Windows::Storage::Streams;
using namespace winrt::Windows::Web::Http;
using namespace winrt::Windows::Web::Http::Filters;

constexpr std::uint32_t kReadBufferSize = 64 * 1024;
constexpr int kMaxRedirects = 5;

bool Fail(std::string* error, std::string_view key) {
  if (error) *error = localization::Text(key);
  return false;
}

template <typename Operation>
auto WaitForNetwork(const Operation& operation, std::stop_token stop) {
  std::stop_callback cancel(stop, [&operation]() noexcept {
    try {
      operation.Cancel();
    } catch (...) {
      // The operation may have finished as the stop request arrived.
    }
  });
  if (operation.wait_for(std::chrono::seconds(60)) == AsyncStatus::Started) {
    operation.Cancel();
    throw winrt::hresult_error(HRESULT_FROM_WIN32(ERROR_TIMEOUT));
  }
  return operation.GetResults();
}

bool IsRedirect(HttpStatusCode status) {
  switch (static_cast<int>(status)) {
    case 301:
    case 302:
    case 303:
    case 307:
    case 308:
      return true;
    default:
      return false;
  }
}

HttpClient MakeReleaseClient() {
  const HttpBaseProtocolFilter filter;
  filter.AllowUI(false);
  filter.AllowAutoRedirect(false);
  filter.AutomaticDecompression(false);
  filter.CacheControl().ReadBehavior(HttpCacheReadBehavior::NoCache);
  filter.CacheControl().WriteBehavior(HttpCacheWriteBehavior::NoCache);
  const HttpClient client(filter);
  client.DefaultRequestHeaders().UserAgent().ParseAdd(L"rb-blitz-xbox-importer/0.1");
  client.DefaultRequestHeaders().AcceptEncoding().ParseAdd(L"identity");
  return client;
}

HttpResponseMessage GetReleaseResponse(const HttpClient& client, Uri uri, std::stop_token stop,
                                       std::string* error) {
  for (int redirects = 0; redirects <= kMaxRedirects && !stop.stop_requested(); ++redirects) {
    const auto response =
        WaitForNetwork(client.GetAsync(uri, HttpCompletionOption::ResponseHeadersRead), stop);
    if (!IsRedirect(response.StatusCode())) return response;

    const auto headers = response.Headers();
    if (redirects < kMaxRedirects && headers.HasKey(L"Location")) {
      uri = uri.CombineUri(headers.Lookup(L"Location"));
      if (uri.SchemeName() == L"https") continue;
    }
    Fail(error, "recomp.setup.ultimate_invalid_redirect");
    return nullptr;
  }
  Fail(error, "recomp.setup.ultimate_download_interrupted");
  return nullptr;
}

bool SaveVerifiedResponse(
    const IHttpContent& content, const installer::PinsUltimate& pins, const fs::path& partial,
    std::stop_token stop, const std::function<void(std::uint64_t, std::uint64_t)>& progress,
    std::string* error) {
  const auto headers = content.Headers();
  const auto length = headers.ContentLength();
  const auto encoding = headers.ContentEncoding();
  if ((length && length.Value() != pins.size) ||
      (encoding.Size() != 0 &&
       (encoding.Size() != 1 || encoding.GetAt(0).ContentCoding() != L"identity"))) {
    return Fail(error, "recomp.setup.ultimate_invalid_response");
  }

  const auto input = WaitForNetwork(content.ReadAsInputStreamAsync(), stop);
  std::ofstream output(partial, std::ios::binary | std::ios::trunc);
  if (!output) return Fail(error, "recomp.setup.ultimate_cannot_create");

  const Buffer buffer(kReadBufferSize);
  util::Sha256 hash;
  std::uint64_t received = 0;
  while (!stop.stop_requested()) {
    const auto bytes = WaitForNetwork(
        input.ReadAsync(buffer, kReadBufferSize, InputStreamOptions::Partial), stop);
    const auto count = bytes.Length();
    if (!count) break;
    if (count > pins.size - received) return Fail(error, "recomp.setup.ultimate_size_mismatch");

    const auto* data = bytes.data();
    output.write(reinterpret_cast<const char*>(data), count);
    if (!output) return Fail(error, "recomp.setup.ultimate_cannot_save");
    hash.Update(data, count);
    received += count;
    if (progress) progress(received, pins.size);
  }
  output.close();
  if (stop.stop_requested()) return Fail(error, "recomp.setup.ultimate_download_interrupted");
  if (!output) return Fail(error, "recomp.setup.ultimate_cannot_finish");
  if (received != pins.size) return Fail(error, "recomp.setup.ultimate_incomplete");
  if (util::ToHex(hash.Final()) != pins.sha256) {
    return Fail(error, "recomp.setup.ultimate_invalid_response");
  }
  return true;
}

}  // namespace

bool DownloadUltimate(
    const fs::path& destination, std::stop_token stop,
    const std::function<void(std::uint64_t, std::uint64_t)>& progress, std::string* error) {
  const auto& pins = installer::EmbeddedPins().ultimate;
  if (!pins.url.starts_with("https://") || !pins.size || pins.sha256.size() != util::kSha256HexSize) {
    return Fail(error, "recomp.setup.ultimate_invalid_config");
  }
  if (stop.stop_requested()) return Fail(error, "recomp.setup.ultimate_download_interrupted");

  fs::path partial = destination;
  partial += L".part";
  const rex::ScopeGuard clean_partial([&partial] {
    std::error_code ignored;
    fs::remove(partial, ignored);
  });
  try {
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    const rex::ScopeGuard leave_apartment([] { winrt::uninit_apartment(); });
    const Uri url(winrt::to_hstring(pins.url));
    const auto client = MakeReleaseClient();
    const auto response = GetReleaseResponse(client, url, stop, error);
    if (!response) return false;
    if (response.StatusCode() != HttpStatusCode::Ok) {
      return Fail(error, "recomp.setup.ultimate_invalid_response");
    }
    if (!SaveVerifiedResponse(response.Content(), pins, partial, stop, progress, error)) return false;
    if (stop.stop_requested()) return Fail(error, "recomp.setup.ultimate_download_interrupted");

    std::error_code rename_error;
    fs::rename(partial, destination, rename_error);
    if (rename_error) return Fail(error, "recomp.setup.ultimate_cannot_finish");
    return true;
  } catch (const winrt::hresult_error&) {
    return Fail(error, stop.stop_requested() ? "recomp.setup.ultimate_download_interrupted"
                                             : "recomp.setup.ultimate_download_failed");
  }
}

}  // namespace rb_blitz::platform::xbox
