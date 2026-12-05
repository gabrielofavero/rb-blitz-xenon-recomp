// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <filesystem>
#include <string>

namespace rb_blitz::platform {

struct AndroidPaths {
  std::filesystem::path game;
  std::filesystem::path user;
  std::filesystem::path cache;
  std::filesystem::path resources;
  std::string initial_version;
  bool completed_setup = false;
};

// Set by the SDL entry point before the title starts and valid until it shuts down.
const AndroidPaths& AndroidAppPaths();

}  // namespace rb_blitz::platform
