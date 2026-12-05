#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace rb_blitz::diag {

// Move the last session aside before the SDK opens a fresh rotating file sink.
// Returns an empty path if diagnostics cannot be prepared safely.
std::filesystem::path PrepareSessionLog(const std::filesystem::path& user_data_root);

// A launch-time snapshot of device and memory details exposed by the host.
std::string DescribeHostSystem();

// Keep launch context after the rotating log's boot lines have rolled away.
bool WriteSessionInfo(const std::filesystem::path& user_data_root,
                      std::string_view game_version, std::string_view build,
                      std::string_view toolchain, const std::filesystem::path& executable,
                      std::string_view renderer, std::string_view host_system);

}  // namespace rb_blitz::diag
