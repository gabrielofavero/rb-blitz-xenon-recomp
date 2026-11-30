#include "probe_storage.h"

#include <winrt/Windows.ApplicationModel.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Storage.h>

#include <array>
#include <cerrno>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string_view>
#include <system_error>

namespace {

namespace fs = std::filesystem;
using winrt::Windows::ApplicationModel::Package;
using winrt::Windows::Foundation::GuidHelper;
using winrt::Windows::Storage::ApplicationData;

std::wstring Failure(std::wstring_view operation, const std::error_code& error) {
  std::wstring detail = std::wstring{operation} + L" failed";
  if (error) {
    detail += L" (";
    const std::string_view category{error.category().name()};
    detail.append(category.begin(), category.end());
    detail += L" " + std::to_wstring(error.value()) + L")";
  }
  return detail;
}

std::wstring CheckManifest() {
  const auto root = Package::Current().InstalledLocation().Path();
  if (root.empty()) return L"InstalledLocation returned an empty path";
  errno = 0;
  std::ifstream manifest(fs::path{root.c_str()} / L"AppxManifest.xml", std::ios::binary);
  if (manifest.get() == std::char_traits<char>::eof()) {
    return Failure(L"read AppxManifest.xml", {errno, std::generic_category()});
  }
  return {};
}

std::wstring CheckWritable(const fs::path& root) {
  if (root.empty()) return L"application storage returned an empty path";
  auto name = std::wstring{L"rb-blitz-storage-probe-"};
  name += winrt::to_hstring(GuidHelper::CreateNewGuid()).c_str();
  const auto directory = root / name;
  std::error_code error;
  if (!fs::create_directory(directory, error)) return Failure(L"create fixture directory", error);

  const auto input_path = directory / L"fixture.tmp";
  const auto renamed_path = directory / L"fixture.ready";
  constexpr std::string_view payload = "Xbox Dev Mode storage probe\n";
  std::wstring detail = [&]() -> std::wstring {
    errno = 0;
    std::ofstream output(input_path, std::ios::binary);
    output.write(payload.data(), static_cast<std::streamsize>(payload.size()));
    output.close();
    if (!output) return Failure(L"write and close fixture", {errno, std::generic_category()});

    fs::rename(input_path, renamed_path, error);
    if (error) return Failure(L"rename fixture", error);

    errno = 0;
    std::ifstream input(renamed_path, std::ios::binary);
    std::array<char, payload.size()> bytes{};
    if (!input.read(bytes.data(), static_cast<std::streamsize>(bytes.size()))) {
      return Failure(L"read renamed fixture", {errno, std::generic_category()});
    }
    if (std::string_view{bytes.data(), bytes.size()} != payload ||
        input.peek() != std::char_traits<char>::eof() || input.bad()) {
      return L"renamed fixture contents differ";
    }
    return {};
  }();

  const auto cleanup_failure = [&](std::wstring_view operation) {
    if (!detail.empty()) detail += L"; ";
    detail += Failure(operation, error);
  };
  const bool removed = fs::remove(renamed_path, error);
  if (error || (!removed && detail.empty())) cleanup_failure(L"remove renamed fixture");
  fs::remove(input_path, error);
  if (error) cleanup_failure(L"remove original fixture");
  if (!fs::remove(directory, error)) cleanup_failure(L"remove fixture directory");
  return detail;
}

}  // namespace

std::wstring CollectStorageDiagnostics() {
  std::wstring report;
  bool success = true;
  const auto check = [&](std::wstring_view label, auto operation) {
    report += label;
    report += L": ";
    try {
      const auto failure = operation();
      if (failure.empty()) {
        report += L"PASS";
      } else {
        success = false;
        report += L"FAIL (" + failure + L")";
      }
    } catch (const winrt::hresult_error& error) {
      success = false;
      report += L"FAIL (WinRT ";
      report += std::to_wstring(static_cast<std::int32_t>(error.code()));
      report += L")";
    }
    report += L"\r\n";
  };

  check(L"Storage package manifest", CheckManifest);
  check(L"Storage LocalState", [] {
    return CheckWritable(ApplicationData::Current().LocalFolder().Path().c_str());
  });
  check(L"Storage LocalCache", [] {
    return CheckWritable(ApplicationData::Current().LocalCacheFolder().Path().c_str());
  });
  report += success ? L"Storage result: PASS\r\n" : L"Storage result: FAIL\r\n";
  return report;
}
