// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <functional>
#include <memory>
#include <rex/input_keys.h>
namespace rex::ui { class IDialog; class IUISystem; }
namespace rex::gpu { class IGraphicsPresentation; }
namespace rb_blitz::ui {
// Samples committed SDL and native window geometry on the platform UI thread.
void ObserveMobileWindowGeometry(rex::ui::IUISystem& context);
bool HandleMobileRotationPreview(rex::ui::IUISystem& context, rex::InputEvent& event);
// Updates presentation state on the UI thread; draws no host UI.
std::unique_ptr<rex::ui::IDialog> CreateGameplayPresentation(
    rex::ui::IUISystem& context,
    std::function<rex::gpu::IGraphicsPresentation*()> presentation,
    std::function<void()> preview_notification = {});
}
