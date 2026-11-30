#include "probe_memory.h"

#include <windows.h>
#include <winrt/base.h>

#include <array>
#include <cstdint>
#include <format>
#include <string_view>

namespace {

struct ViewRange {
  ULONG64 guest_offset;
  SIZE_T size;
  ULONG64 section_offset;
};

// GuestAddressSpace::MapViews in rexglue-sdk/src/kernel/memory.cpp.
constexpr std::array kViews{
    ViewRange{0x00000000, 0x40000000, 0x000000000},
    ViewRange{0x40000000, 0x3F000000, 0x040000000},
    ViewRange{0x7F000000, 0x01000000, 0x100000000},
    ViewRange{0x80000000, 0x10000000, 0x080000000},
    ViewRange{0x90000000, 0x10000000, 0x080000000},
    ViewRange{0xA0000000, 0x20000000, 0x100000000},
    ViewRange{0xC0000000, 0x20000000, 0x100000000},
    ViewRange{0xE0000000, 0x20000000, 0x100001000},
    ViewRange{0x100000000, 0x20000000, 0x100000000},
};
constexpr ULONG64 kGuestSpan = 0x120000000;
constexpr ULONG64 kPhysicalSectionOffset = 0x100000000;
constexpr std::array<std::size_t, 5> kPhysicalViews{2, 5, 6, 7, 8};
constexpr auto kUnalignedAlias = 3u;

using PhysicalPages = std::array<void*, kPhysicalViews.size()>;

struct View {
  void* address = nullptr;
  bool mapped = false;

  ~View() { Release(); }

  DWORD Release() {
    if (!address) {
      return ERROR_SUCCESS;
    }
    const bool released = mapped ? UnmapViewOfFile(address) : VirtualFree(address, 0, MEM_RELEASE);
    if (!released) {
      return GetLastError();
    }
    address = nullptr;
    mapped = false;
    return ERROR_SUCCESS;
  }
};

using Views = std::array<View, kViews.size()>;

ULONG64 AlignedSectionOffset(std::size_t index, SIZE_T page_size) {
  return kViews[index].section_offset & ~(static_cast<ULONG64>(page_size) - 1);
}

bool ReleaseViews(Views& views, std::wstring& report) {
  bool released = true;
  for (std::size_t index = views.size(); index-- > 0;) {
    auto& view = views[index];
    if (const DWORD error = view.Release(); error != ERROR_SUCCESS) {
      report += std::format(L"  {} view {} at 0x{:X} failed, Win32 {}\r\n",
                            view.mapped ? L"UnmapViewOfFile" : L"VirtualFree", index,
                            reinterpret_cast<std::uintptr_t>(view.address), error);
      released = false;
    }
  }
  return released;
}

bool MapViews(HANDLE section, std::uintptr_t base, SIZE_T page_size, Views& views,
              std::wstring& report) {
  for (std::size_t index = 0; index < kViews.size(); ++index) {
    const auto& range = kViews[index];
    const auto file_offset = AlignedSectionOffset(index, page_size);
    const auto requested = reinterpret_cast<void*>(base + range.guest_offset);
    auto& view = views[index];
    const auto failure = [&](std::wstring_view operation, DWORD error) {
      report += std::format(L"  Base 0x{:X}, view {}, address 0x{:X}, size 0x{:X}, "
                            L"section offset 0x{:X}: {} failed, Win32 {}\r\n",
                            base, index, base + range.guest_offset, range.size, file_offset,
                            operation, error);
    };
    view.address = VirtualAlloc2FromApp(GetCurrentProcess(), requested, range.size,
                                       MEM_RESERVE | MEM_RESERVE_PLACEHOLDER, PAGE_NOACCESS,
                                       nullptr, 0);
    if (!view.address) {
      failure(L"VirtualAlloc2FromApp", GetLastError());
      return false;
    }
    if (view.address != requested) {
      failure(L"placeholder exact-address check", ERROR_INVALID_ADDRESS);
      return false;
    }
    auto* mapped = MapViewOfFile3FromApp(section, GetCurrentProcess(), view.address, file_offset,
                                        range.size, MEM_REPLACE_PLACEHOLDER, PAGE_READWRITE,
                                        nullptr, 0);
    if (!mapped) {
      failure(L"MapViewOfFile3FromApp", GetLastError());
      return false;
    }
    view.address = mapped;
    view.mapped = true;
    if (mapped != requested) {
      failure(L"mapping exact-address check", ERROR_INVALID_ADDRESS);
      return false;
    }
  }
  return true;
}

bool CheckPage(void* address, DWORD state, DWORD protection, std::wstring_view stage,
               std::wstring& report) {
  MEMORY_BASIC_INFORMATION info{};
  if (!VirtualQuery(address, &info, sizeof(info))) {
    report += std::format(L"  {}: VirtualQuery failed, Win32 {}\r\n", stage, GetLastError());
    return false;
  }
  if (info.State != state || (protection && info.Protect != protection)) {
    report += std::format(L"  {} at 0x{:X}: state 0x{:X}, protection 0x{:X}; "
                          L"expected state 0x{:X}, protection 0x{:X}\r\n",
                          stage, reinterpret_cast<std::uintptr_t>(address), info.State,
                          info.Protect, state, protection);
    return false;
  }
  return true;
}

// Guard the actual access so an unexpected sandbox fault is recorded with its exception code.
DWORD TouchAliases(const PhysicalPages& pages, std::size_t writer, std::uint8_t value,
                   std::size_t& reader) noexcept {
  __try {
    *static_cast<volatile std::uint8_t*>(pages[writer]) = value;
    for (reader = 0; reader < pages.size(); ++reader) {
      if (*static_cast<volatile const std::uint8_t*>(pages[reader]) != value) {
        break;
      }
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return GetExceptionCode();
  }
  return 0;
}

bool CheckCoherence(const PhysicalPages& pages, std::size_t writer, std::uint8_t value,
                    std::wstring& report) {
  std::size_t reader = writer;
  if (const DWORD code = TouchAliases(pages, writer, value, reader)) {
    report += std::format(L"  Alias access, writer view {}, current view {}: exception 0x{:08X}\r\n",
                          kPhysicalViews[writer], kPhysicalViews[reader], code);
    return false;
  }
  if (reader != pages.size()) {
    report += std::format(L"  Coherence mismatch, writer view {}, reader view {}\r\n",
                          kPhysicalViews[writer], kPhysicalViews[reader]);
    return false;
  }
  return true;
}

bool ExercisePages(const Views& views, SIZE_T page_size, std::wstring& report) {
  PhysicalPages pages{};
  const ULONG64 page_offset = kPhysicalSectionOffset + page_size;
  for (std::size_t i = 0; i < pages.size(); ++i) {
    const auto index = kPhysicalViews[i];
    pages[i] = static_cast<std::uint8_t*>(views[index].address) +
               (page_offset - AlignedSectionOffset(index, page_size));
  }
  auto* const raw_page = pages.back();
  if (!CheckPage(raw_page, MEM_RESERVE, 0, L"before commit", report)) {
    return false;
  }
  auto* committed = VirtualAllocFromApp(raw_page, page_size, MEM_COMMIT, PAGE_READWRITE);
  if (!committed || committed != raw_page) {
    report += std::format(L"  VirtualAllocFromApp commit failed, Win32 {}\r\n",
                          committed ? ERROR_INVALID_ADDRESS : GetLastError());
    return false;
  }
  report += std::format(L"  Committed one {}-byte page at section offset 0x{:X}\r\n",
                        page_size, page_offset);
  for (std::size_t i = 0; i < pages.size(); ++i) {
    if (!CheckPage(pages[i], MEM_COMMIT, PAGE_READWRITE,
                   std::format(L"committed physical view {}", kPhysicalViews[i]), report)) {
      return false;
    }
  }
  if (!CheckCoherence(pages, pages.size() - 1, 0x5A, report) ||
      !CheckCoherence(pages, kUnalignedAlias, 0xA5, report)) {
    return false;
  }

  auto* const protected_page = pages[kUnalignedAlias];
  ULONG old_protection = 0;
  if (!VirtualProtectFromApp(protected_page, page_size, PAGE_READONLY, &old_protection)) {
    report += std::format(L"  VirtualProtectFromApp to PAGE_READONLY failed, Win32 {}\r\n",
                          GetLastError());
    return false;
  }
  if (old_protection != PAGE_READWRITE) {
    report += std::format(L"  VirtualProtectFromApp returned unexpected old protection 0x{:X}\r\n",
                          old_protection);
    return false;
  }
  if (!CheckPage(protected_page, MEM_COMMIT, PAGE_READONLY, L"protected alias", report) ||
      !CheckPage(raw_page, MEM_COMMIT, PAGE_READWRITE, L"raw alias after protection", report) ||
      !CheckCoherence(pages, pages.size() - 1, 0x3C, report)) {
    return false;
  }
  if (!VirtualProtectFromApp(protected_page, page_size, PAGE_READWRITE, &old_protection)) {
    report += std::format(L"  VirtualProtectFromApp to PAGE_READWRITE failed, Win32 {}\r\n",
                          GetLastError());
    return false;
  }
  return CheckPage(protected_page, MEM_COMMIT, PAGE_READWRITE, L"restored alias", report);
}

bool VerifyRawGpuPrecommit(const Views& views, SIZE_T page_size, std::wstring& report) {
  // The SDK precommits the entire raw physical view for GPU access.
  auto* base = static_cast<std::uint8_t*>(views.back().address);
  const auto length = kViews.back().size;
  const auto committed = VirtualAllocFromApp(base, length, MEM_COMMIT, PAGE_READWRITE);
  if (committed != base) {
    const auto error = committed ? ERROR_INVALID_ADDRESS : GetLastError();
    report += std::format(L"Raw GPU range precommit: FAIL (Win32 {})\r\n", error);
    return false;
  }
  const bool valid = CheckPage(base, MEM_COMMIT, PAGE_READWRITE, L"raw GPU first page", report) &&
                     CheckPage(base + length - page_size, MEM_COMMIT, PAGE_READWRITE,
                               L"raw GPU last page", report);
  if (valid) {
    report += std::format(L"Raw GPU range precommit: PASS (0x{:X} bytes)\r\n", length);
  }
  return valid;
}

}  // namespace

std::wstring CollectGuestMemoryDiagnostics() {
  SYSTEM_INFO system{};
  GetSystemInfo(&system);
  const SIZE_T page_size = system.dwPageSize;
  const ULONG64 granularity = system.dwAllocationGranularity;
  const ULONG64 section_size = ((kGuestSpan + granularity * 2 - 1) / granularity) * granularity;
  std::wstring report = std::format(
      L"Guest memory probe: page {} bytes, granularity {} bytes, reserved section 0x{:X} bytes\r\n",
      page_size, granularity, section_size);
  const auto name = std::format(L"Local\\RBBlitzGuestMemoryProbe_{:X}_{:X}", GetCurrentProcessId(),
                                GetTickCount64());
  SetLastError(ERROR_SUCCESS);
  winrt::handle section{CreateFileMappingFromApp(INVALID_HANDLE_VALUE, nullptr,
                                               PAGE_READWRITE | SEC_RESERVE, section_size,
                                               name.c_str())};
  const DWORD section_error = GetLastError();
  if (!section || section_error == ERROR_ALREADY_EXISTS) {
    report += std::format(L"Guest memory result: FAIL (CreateFileMappingFromApp, Win32 {})\r\n",
                          section_error);
    return report;
  }

  Views views{};
  for (unsigned shift = 32; shift < 64; ++shift) {
    const auto base = std::uintptr_t{1} << shift;
    if (MapViews(section.get(), base, page_size, views, report)) {
      report += std::format(L"  Mapped all {} sparse views at base 0x{:X}\r\n", views.size(), base);
      const bool tested = ExercisePages(views, page_size, report) &&
                          VerifyRawGpuPrecommit(views, page_size, report);
      const bool released = ReleaseViews(views, report);
      report += tested && released ? L"Guest memory result: PASS (aliases, protection, precommit)\r\n"
                                  : L"Guest memory result: FAIL (page validation or cleanup)\r\n";
      return report;
    }
    if (!ReleaseViews(views, report)) {
      report += L"Guest memory result: FAIL (cleanup after failed base attempt)\r\n";
      return report;
    }
  }
  report += L"Guest memory result: FAIL (no exact-address mapping)\r\n";
  return report;
}
