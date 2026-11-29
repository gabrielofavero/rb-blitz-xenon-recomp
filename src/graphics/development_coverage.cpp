#include "graphics/shader_coverage.h"
#include "generated/preparation_catalogue.h"
#include <atomic>
#include <cstdlib>
#include <string_view>
#include <rex/logging/log_category.h>

namespace rb_blitz::graphics {
namespace {
std::atomic<bool> shader_run_active{false};

bool IsShaderRunDirectory(const std::filesystem::path& executable,
                          const std::filesystem::path& cache,
                          const std::filesystem::path& user_data) {
  const char* requested = std::getenv("RBBLITZ_SHADER_RUN");
  if (!requested || std::string_view(requested) != "1" ||
      cache.filename() != "cache" || user_data.filename() != "user-data")
    return false;
  const auto run = cache.parent_path();
  const auto development_journal = executable.parent_path() / RBBLITZ_DEVELOPMENT_JOURNAL;
  const auto runs = development_journal.parent_path().parent_path() / "shader-run" / "runs";
  const auto runs_identity = DevelopmentDirectoryIdentity(runs);
  const auto run_identity = DevelopmentDirectoryIdentity(run);
  return !runs_identity.empty() && !run_identity.empty() &&
         DevelopmentDirectoryIdentity(run.parent_path()) == runs_identity &&
         DevelopmentDirectoryIdentity(user_data.parent_path()) == run_identity;
}
}  // namespace

bool IsDevelopmentBuild(const std::filesystem::path& executable) {
  return DevelopmentDirectoryIdentity(executable.parent_path()) ==
         RBBLITZ_DEVELOPMENT_DIRECTORY_HASH;
}

bool IsShaderRunActive() {
  return shader_run_active.load(std::memory_order_relaxed);
}

std::unique_ptr<CoverageRecorder> StartDevelopmentCoverage(
    const std::filesystem::path& executable, const std::filesystem::path& cache) {
  if (!IsDevelopmentBuild(executable))
    return {};
  return std::make_unique<CoverageRecorder>(kPreparationCatalogue,cache,
      executable.parent_path()/RBBLITZ_DEVELOPMENT_JOURNAL,[](const std::string& message) {
        REXLOG_INFO("shader_coverage: {}",message);
      });
}

std::unique_ptr<CoverageRecorder> StartCoverage(
    const std::filesystem::path& executable, const std::filesystem::path& cache,
    const std::filesystem::path& user_data_root) {
  shader_run_active.store(false, std::memory_order_relaxed);
  if (IsDevelopmentBuild(executable)) {
    if (IsShaderRunDirectory(executable, cache, user_data_root)) {
      shader_run_active.store(true, std::memory_order_relaxed);
      return std::make_unique<CoverageRecorder>(
          kPreparationCatalogue, cache, cache.parent_path() / "discoveries.jsonl",
          [](const std::string& message) { REXLOG_INFO("shader_coverage: {}", message); });
    }
    return StartDevelopmentCoverage(executable, cache);
  }
  if (user_data_root.empty()) return {};
  return std::make_unique<CoverageRecorder>(
      kPreparationCatalogue, cache, user_data_root / "Diagnostics" / "unmapped-shaders.jsonl",
      [](const std::string& message) { REXLOG_INFO("shader_coverage: {}", message); });
}
}  // namespace rb_blitz::graphics
