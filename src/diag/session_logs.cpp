#include "diag/session_logs.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <optional>
#include <sstream>
#include <system_error>
#include <thread>

#if defined(_WIN32)
#include <windows.h>
#if defined(_M_X64) || defined(__x86_64__)
#include <intrin.h>
#endif
#if defined(RB_BLITZ_XBOX_UWP)
#include <charconv>
#include <winrt/Windows.System.h>
#include <winrt/Windows.System.Profile.h>
#endif
#else
#include <sys/utsname.h>
#endif

#if defined(__APPLE__)
#include <sys/sysctl.h>
#if defined(RB_BLITZ_IOS)
#include <os/proc.h>
#else
#include <mach/mach.h>
#endif
#elif defined(__ANDROID__)
#include <sys/system_properties.h>
#endif

namespace rb_blitz::diag {
namespace {
namespace fs = std::filesystem;

bool MoveIfPresent(const fs::path& from, const fs::path& to) {
  std::error_code error;
  if (!fs::exists(from, error)) return !error;
  fs::remove(to, error);
  if (error) return false;
  fs::rename(from, to, error);
  return !error;
}

bool RemoveIfPresent(const fs::path& path) {
  std::error_code error;
  fs::remove(path, error);
  return !error;
}

struct HostSystem {
  std::string_view platform;
  std::string os_version;
  std::string device_family;
  std::string device_model;
  std::string cpu_model;
  std::string host_arch;
  std::optional<std::uint64_t> memory_total;
  std::optional<std::uint64_t> memory_available;
  std::optional<std::uint64_t> app_memory_limit;
  std::optional<std::uint64_t> app_memory_headroom;
};

std::string CleanField(std::string_view input) {
  std::string value(input.substr(0, 256));
  std::replace_if(value.begin(), value.end(), [](unsigned char c) { return c < 32 || c == 127; }, ' ');
  const auto first = value.find_first_not_of(' ');
  if (first == std::string::npos) return {};
  return value.substr(first, value.find_last_not_of(' ') - first + 1);
}

std::string_view ProcessArchitecture() {
#if defined(_M_ARM64) || defined(__aarch64__)
  return "arm64";
#elif defined(_M_X64) || defined(__x86_64__)
  return "x86_64";
#else
  return "unknown";
#endif
}

#if defined(_WIN32)
std::string WindowsCpuModel() {
#if defined(_M_X64) || defined(__x86_64__)
  int words[4]{};
  __cpuidex(words, static_cast<int>(0x80000000u), 0);
  if (static_cast<unsigned>(words[0]) >= 0x80000004u) {
    int brand[12]{};
    for (unsigned i = 0; i < 3; ++i)
      __cpuidex(brand + i * 4, static_cast<int>(0x80000002u + i), 0);
    std::string model(reinterpret_cast<const char*>(brand), sizeof(brand));
    const auto nul = model.find('\0');
    if (nul != model.npos) model.resize(nul);
    return model;
  }
#endif
  return {};
}

void ReadHostSystem(HostSystem& host) {
  MEMORYSTATUSEX memory{};
  memory.dwLength = sizeof(memory);
  if (GlobalMemoryStatusEx(&memory)) {
    host.memory_total = memory.ullTotalPhys;
    host.memory_available = memory.ullAvailPhys;
  }
  host.cpu_model = WindowsCpuModel();
#if defined(RB_BLITZ_XBOX_UWP)
  host.platform = "Xbox Dev Mode";
  try {
    using winrt::Windows::System::Profile::AnalyticsInfo;
    const auto version = AnalyticsInfo::VersionInfo();
    host.device_family = winrt::to_string(version.DeviceFamily());
    const auto encoded = winrt::to_string(version.DeviceFamilyVersion());
    std::uint64_t value = 0;
    const auto parsed = std::from_chars(encoded.data(), encoded.data() + encoded.size(), value);
    if (parsed.ec == std::errc{} && parsed.ptr == encoded.data() + encoded.size()) {
      host.os_version = std::to_string(value >> 48) + '.' +
          std::to_string((value >> 32) & 0xffff) + '.' +
          std::to_string((value >> 16) & 0xffff) + '.' + std::to_string(value & 0xffff);
    }
  } catch (const winrt::hresult_error&) {
  }
  try {
    using winrt::Windows::System::MemoryManager;
    const auto limit = MemoryManager::AppMemoryUsageLimit();
    if (limit > 0) {
      const auto usage = MemoryManager::AppMemoryUsage();
      host.app_memory_limit = limit;
      host.app_memory_headroom = limit - std::min(limit, usage);
    }
  } catch (const winrt::hresult_error&) {
  }
#else
  host.platform = "Windows";
  SYSTEM_INFO system{};
  GetNativeSystemInfo(&system);
  if (system.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64) host.host_arch = "arm64";
  if (system.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64) host.host_arch = "x86_64";
  using QueryVersion = LONG (WINAPI*)(OSVERSIONINFOW*);
  if (const auto ntdll = GetModuleHandleW(L"ntdll.dll")) {
    const auto query = reinterpret_cast<QueryVersion>(GetProcAddress(ntdll, "RtlGetVersion"));
    OSVERSIONINFOW version{};
    version.dwOSVersionInfoSize = sizeof(version);
    if (query && query(&version) == 0) {
      host.os_version = std::to_string(version.dwMajorVersion) + '.' +
          std::to_string(version.dwMinorVersion) + '.' + std::to_string(version.dwBuildNumber);
    }
  }
#endif
}
#elif defined(__APPLE__)
std::string SysctlText(const char* name) {
  char data[256]{};
  size_t size = sizeof(data);
  if (sysctlbyname(name, data, &size, nullptr, 0) != 0 || size == 0) return {};
  return std::string(data, size - 1);
}

void ReadHostSystem(HostSystem& host) {
  host.os_version = SysctlText("kern.osproductversion");
  host.cpu_model = SysctlText("machdep.cpu.brand_string");
  utsname kernel{};
  if (uname(&kernel) == 0) {
    host.host_arch = kernel.machine;
    if (host.os_version.empty()) host.os_version = std::string(kernel.sysname) + ' ' + kernel.release;
  }
  std::uint64_t memory = 0;
  size_t size = sizeof(memory);
  if (sysctlbyname("hw.memsize", &memory, &size, nullptr, 0) == 0 && size == sizeof(memory))
    host.memory_total = memory;
#if defined(RB_BLITZ_IOS)
  host.platform = "iOS";
  host.device_model = SysctlText("hw.machine");
  host.app_memory_headroom = os_proc_available_memory();
#else
  host.platform = "macOS";
  host.device_model = SysctlText("hw.model");
  // Free and inactive pages give a reclaimable RAM estimate at launch.
  const auto port = mach_host_self();
  vm_size_t page_size = 0;
  vm_statistics64_data_t stats{};
  mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
  if (host_page_size(port, &page_size) == KERN_SUCCESS &&
      host_statistics64(port, HOST_VM_INFO64, reinterpret_cast<host_info64_t>(&stats), &count) ==
          KERN_SUCCESS)
    host.memory_available = (std::uint64_t{stats.free_count} + stats.inactive_count) * page_size;
  mach_port_deallocate(mach_task_self(), port);
#endif
}
#else
std::string ReadTextField(const char* path, std::string_view name, char separator) {
  std::ifstream file(path);
  for (std::string line; std::getline(file, line);) {
    const auto split = line.find(separator);
    if (split != line.npos && CleanField(std::string_view(line).substr(0, split)) == name)
      return CleanField(std::string_view(line).substr(split + 1));
  }
  return {};
}

#if defined(__ANDROID__)
std::string AndroidProperty(const char* name) {
  char value[PROP_VALUE_MAX]{};
  return std::string(value, __system_property_get(name, value));
}
#endif

void ReadHostSystem(HostSystem& host) {
#if defined(__ANDROID__)
  host.platform = "Android";
  host.os_version = AndroidProperty("ro.build.version.release");
  if (const auto api = AndroidProperty("ro.build.version.sdk"); !api.empty()) {
    host.os_version = host.os_version.empty() ? "API " + api : host.os_version + " (API " + api + ')';
  }
  host.device_model = AndroidProperty("ro.product.model");
  host.cpu_model = AndroidProperty("ro.soc.model");
#else
  host.platform = "Linux";
  host.os_version = ReadTextField("/etc/os-release", "PRETTY_NAME", '=');
  if (host.os_version.size() >= 2 && host.os_version.front() == '"' && host.os_version.back() == '"')
    host.os_version = host.os_version.substr(1, host.os_version.size() - 2);
#endif
  if (host.cpu_model.empty()) host.cpu_model = ReadTextField("/proc/cpuinfo", "model name", ':');
  utsname kernel{};
  if (uname(&kernel) == 0) {
    host.host_arch = kernel.machine;
    if (!host.os_version.empty()) host.os_version += ", ";
    host.os_version += "kernel ";
    host.os_version += kernel.release;
  }
  std::ifstream meminfo("/proc/meminfo");
  for (std::string line; std::getline(meminfo, line);) {
    if (!line.starts_with("MemTotal:") && !line.starts_with("MemAvailable:")) continue;
    std::istringstream value(line);
    std::string field, unit;
    std::uint64_t kib = 0;
    if (value >> field >> kib >> unit && unit == "kB") {
      if (field == "MemTotal:") host.memory_total = kib * 1024;
      if (field == "MemAvailable:") host.memory_available = kib * 1024;
    }
    if (host.memory_total && host.memory_available) break;
  }
}
#endif
}  // namespace

std::string DescribeHostSystem() {
  HostSystem host{};
  ReadHostSystem(host);
  std::ostringstream output;
  const auto text = [&](std::string_view field, std::string_view value) {
    if (const auto clean = CleanField(value); !clean.empty())
      output << field << '=' << std::quoted(clean) << '\n';
  };
  const auto memory = [&](std::string_view field, std::optional<std::uint64_t> bytes) {
    if (bytes) output << field << '=' << (*bytes >> 20) << '\n';
  };
  text("platform", host.platform);
  text("os_version", host.os_version);
  text("device_family", host.device_family);
  text("device_model", host.device_model);
  text("cpu_model", host.cpu_model);
  text("host_arch", host.host_arch);
  text("process_arch", ProcessArchitecture());
  if (const auto cpus = std::thread::hardware_concurrency(); cpus != 0)
    output << "logical_processors=" << cpus << '\n';
  memory("memory_total_mib", host.memory_total);
  memory("memory_available_mib", host.memory_available);
  memory("app_memory_limit_mib", host.app_memory_limit);
  memory("app_memory_headroom_mib", host.app_memory_headroom);
  return output.str();
}

fs::path PrepareSessionLog(const fs::path& user_data_root) {
  if (user_data_root.empty()) return {};
  const fs::path directory = user_data_root / "Diagnostics";
  std::error_code error;
  const fs::path legacy_directory = user_data_root / "diagnostics";
  if (fs::exists(legacy_directory, error)) {
    const bool destination_exists = fs::exists(directory, error);
    if (error) return {};
    // Also rename on case-insensitive filesystems so Files shows the new spelling.
    if (!destination_exists || fs::equivalent(legacy_directory, directory, error)) {
      fs::rename(legacy_directory, directory, error);
      if (error) return {};
    }
  }
  if (error) return {};
  fs::create_directories(directory, error);
  if (error) return {};

  const auto current = directory / "game.log";
  const bool has_current = fs::exists(current, error);
  if (error) return {};
  const bool has_rotated = fs::exists(directory / "game.1.log", error);
  if (error) return {};
  // A launch can write its summary and then fail before the log sink opens.
  if (!has_current && !has_rotated) return current;

  // spdlog's rotating_file_sink names its first rotated file game.1.log.
  // Move both pieces so reopening the game keeps the complete preceding run.
  if (!RemoveIfPresent(directory / "previous.1.log") ||
      !RemoveIfPresent(directory / "previous.log") ||
      !RemoveIfPresent(directory / "previous-session-info.txt"))
    return {};
  if (!MoveIfPresent(directory / "game.1.log", directory / "previous.1.log") ||
      !MoveIfPresent(current, directory / "previous.log") ||
      !MoveIfPresent(directory / "session-info.txt", directory / "previous-session-info.txt"))
    return {};
  return current;
}

bool WriteSessionInfo(const fs::path& user_data_root, std::string_view game_version,
                      std::string_view build, std::string_view toolchain, const fs::path& executable,
                      std::string_view renderer, std::string_view host_system) {
  std::ofstream output(user_data_root / "Diagnostics" / "session-info.txt",
                       std::ios::binary | std::ios::trunc);
  const auto executable_utf8 = executable.u8string();
  output << "schema=1\nstarted_unix_ms="
         << std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count()
         << "\ngame_version=" << std::quoted(game_version)
         << "\nbuild=" << std::quoted(std::string(build))
         << "\ntoolchain=" << std::quoted(std::string(toolchain))
         << "\nexecutable=" << std::quoted(std::string_view(
                reinterpret_cast<const char*>(executable_utf8.data()), executable_utf8.size()))
         << "\nrenderer_requested=" << std::quoted(renderer)
         << "\ntrace=shader_compile_trace; CPU spans, not GPU execution timestamps\n"
         << host_system;
  output.close();
  return bool(output);
}

}  // namespace rb_blitz::diag
