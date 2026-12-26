// SPDX-License-Identifier: GPL-2.0-only
#include "ui/fps_overlay.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <limits>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <string_view>
#include <utility>

#include <imgui.h>
#include <rex/gpu/graphics_system.h>
#include <rex/ui/ui_system.h>

#include "hooks/render_settings.h"
#include "platform/mobile_window_geometry.h"
#if defined(RB_BLITZ_XBOX_UWP)
#include <winrt/Windows.System.h>
#include "settings/display_runtime.h"
#elif defined(_WIN32)
#include <windows.h>
#include <psapi.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#include <sys/sysctl.h>
#if defined(RB_BLITZ_IOS)
#include <os/proc.h>
#endif
#endif
#include "settings/runtime_settings.h"
#include "ui/portrait_viewport.h"

namespace rb_blitz::ui::fps {
namespace {

// Use the application's memory consumption and the device's memory limit.
std::pair<uint64_t, uint64_t> ReadMemoryUsage() {
#if defined(RB_BLITZ_XBOX_UWP)
  try {
    using winrt::Windows::System::MemoryManager;
    return {MemoryManager::AppMemoryUsage(), MemoryManager::AppMemoryUsageLimit()};
  } catch (const winrt::hresult_error&) {
    return {};
  }
#elif defined(_WIN32)
  PROCESS_MEMORY_COUNTERS memory{};
  MEMORYSTATUSEX system{};
  system.dwLength = sizeof(system);
  if (!K32GetProcessMemoryInfo(GetCurrentProcess(), &memory, sizeof(memory)) ||
      !GlobalMemoryStatusEx(&system)) return {};
  return {memory.WorkingSetSize, system.ullTotalPhys};
#elif defined(__APPLE__)
  task_vm_info_data_t memory{};
  mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
  if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&memory), &count) !=
      KERN_SUCCESS || count < TASK_VM_INFO_REV1_COUNT) return {};
#if defined(RB_BLITZ_IOS)
  return {memory.phys_footprint, memory.phys_footprint + os_proc_available_memory()};
#else
  uint64_t total = 0;
  size_t size = sizeof(total);
  if (sysctlbyname("hw.memsize", &total, &size, nullptr, 0) != 0) return {};
  return {memory.phys_footprint, total};
#endif
#else
  const auto kib = [](const char* path, std::string_view field) -> uint64_t {
    std::ifstream file(path);
    for (std::string key; file >> key;) {
      if (key == field) {
        uint64_t value = 0;
        return file >> value ? value * 1024 : 0;
      }
      file.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
    }
    return 0;
  };
  return {kib("/proc/self/status", "VmRSS:"), kib("/proc/meminfo", "MemTotal:")};
#endif
}

void FormatMemory(char* buffer, size_t size, uint64_t bytes) {
  if (bytes >= (1ull << 30))
    std::snprintf(buffer, size, "%.1f GiB", double(bytes) / (1ull << 30));
  else
    std::snprintf(buffer, size, "%.0f MiB", double(bytes) / (1ull << 20));
}

class FpsOverlay final : public rex::ui::DialogBase {
 public:
  bool NeedsContinuousPaint() const override { return settings::title::fps_counter.Get() != "off"; }

  bool Draw(ImGuiIO& io) override {
    const auto position = settings::title::fps_counter.Get();
    const ImVec2 display = io.DisplaySize;
    if (position == "off" || display.x <= 0 || display.y <= 0) return true;

    auto* graphics = REX_INTERFACE(rex::gpu::IGraphicsSystem);
    if (!graphics) return true;
    const auto stats = graphics->GetFrameStats();
    if (!stats.frame_count) return true;

    const auto viewport = CurrentPortraitViewport();
    auto internal = settings::CurrentInternalRenderSize();
    if (internal.height <= 0)
      internal.height = settings::BootRenderHeight() * graphics->GetSettings().resolution_scale_y.Get();

    const auto now = std::chrono::steady_clock::now();
    if (now >= next_sample_) {
      memory_ = ReadMemoryUsage();
#if defined(RB_BLITZ_XBOX_UWP)
      hdmi_height_ = settings::XboxHdmiDisplaySize().height;
#endif
      next_sample_ = now + std::chrono::seconds(1);
    }

    char resolution[48];
#if defined(RB_BLITZ_XBOX_UWP)
    if (hdmi_height_ > 0)
      std::snprintf(resolution, sizeof(resolution), "%dp / %dp", internal.height, hdmi_height_);
    else
      std::snprintf(resolution, sizeof(resolution), "%dp / --", internal.height);
#else
    int display_height = int(std::lround(display.y * io.DisplayFramebufferScale.y));
    const auto geometry = platform::CurrentMobileWindowGeometry();
    if (geometry.active && geometry.drawable_height > 0) display_height = geometry.drawable_height;
    else if (viewport.drawable_height > 0) display_height = viewport.drawable_height;
    std::snprintf(resolution, sizeof(resolution), "%dp / %dp", internal.height, display_height);
#endif

    char used[24], total[24], memory[52];
    FormatMemory(used, sizeof(used), memory_.first);
    FormatMemory(total, sizeof(total), memory_.second);
    std::snprintf(memory, sizeof(memory), "%s / %s", used, total);

    ImVec2 safe_min(0, 0), safe_max = display;
    if (viewport.width > 0 && viewport.height > 0 &&
        viewport.safe_width > 0 && viewport.safe_height > 0 &&
        std::abs(viewport.width / viewport.height - display.x / display.y) <= .02f) {
      const float x = display.x / viewport.width, y = display.y / viewport.height;
      safe_min = {viewport.safe_x * x, viewport.safe_y * y};
      safe_max = {(viewport.safe_x + viewport.safe_width) * x,
                  (viewport.safe_y + viewport.safe_height) * y};
    }

    char label[32];
    std::snprintf(label, sizeof(label), "%.0f FPS", stats.fps);
    const float scale = std::clamp(std::min(display.x, display.y) / 720.f, .8f, 1.5f);
    const float margin = 12.f * scale;
    const float top_margin = 4.f * scale;
    const ImVec2 padding(7.f * scale, 4.f * scale);
    const float font_size = 16.f * scale;
    ImFont* font = ImGui::GetFont();
    ImVec2 text = font->CalcTextSizeA(font_size, FLT_MAX, 0, label);
    const auto resolution_text = font->CalcTextSizeA(font_size, FLT_MAX, 0, resolution);
    const auto memory_text = font->CalcTextSizeA(font_size, FLT_MAX, 0, memory);
    const float second_line = text.y + 2.f * scale;
    const float third_line = second_line + resolution_text.y + 2.f * scale;
    text.x = std::max({text.x, resolution_text.x, memory_text.x});
    text.y = third_line + memory_text.y;
    const ImVec2 size(text.x + padding.x * 2, text.y + padding.y * 2);
    if (size.x + margin * 2 > safe_max.x - safe_min.x ||
        size.y + margin * 2 > safe_max.y - safe_min.y) return true;

    const bool right = position == "top_right" || position == "bottom_right";
    const bool bottom = position == "bottom_left" || position == "bottom_right";
    // In portrait, a centered camera cutout leaves the upper corners clear.
    // Keep the landscape safe insets for cutouts and desktop menu bars.
    const float top = display.x < display.y ? top_margin : safe_min.y + margin;
    const ImVec2 origin(right ? safe_max.x - margin - size.x : safe_min.x + margin,
                        bottom ? safe_max.y - margin - size.y : top);

    // Keep the counter behind other host UI and outside ImGui's input handling.
    auto* draw = ImGui::GetBackgroundDrawList();
    draw->AddRectFilled(origin, {origin.x + size.x, origin.y + size.y},
                        IM_COL32(0, 0, 0, 190), 4.f * scale);
    draw->AddText(font, font_size, {origin.x + padding.x, origin.y + padding.y},
                  IM_COL32_WHITE, label);
    draw->AddText(font, font_size, {origin.x + padding.x, origin.y + padding.y + second_line},
                  IM_COL32_WHITE, resolution);
    draw->AddText(font, font_size, {origin.x + padding.x, origin.y + padding.y + third_line},
                  IM_COL32_WHITE, memory);
    return true;
  }

 private:
  std::chrono::steady_clock::time_point next_sample_{};
  std::pair<uint64_t, uint64_t> memory_{};
#if defined(RB_BLITZ_XBOX_UWP)
  int hdmi_height_ = 0;
#endif
};
}  // namespace

std::unique_ptr<rex::ui::IDialog> CreateOverlay() {
  return std::make_unique<FpsOverlay>();
}
}  // namespace rb_blitz::ui::fps
