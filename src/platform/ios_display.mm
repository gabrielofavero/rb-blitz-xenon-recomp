// SPDX-License-Identifier: GPL-2.0-only
#include "platform/ios_display.h"
#include <rex/logging/log_category.h>
#import <QuartzCore/QuartzCore.h>
#import <UIKit/UIKit.h>
#include <dispatch/dispatch.h>

@interface RBBLitzRefreshHintTarget : NSObject
- (void)displayTick:(CADisplayLink*)link;
@end

@implementation RBBLitzRefreshHintTarget
- (void)displayTick:(CADisplayLink*)link {
  (void)link;  // The Vulkan presenter owns frame submission.
}
@end

namespace rb_blitz::platform {
namespace {
void InvalidateRefreshHint(void* retained_link) {
  if (!retained_link) return;
  CADisplayLink* link = (__bridge_transfer CADisplayLink*)retained_link;
  if (NSThread.isMainThread) [link invalidate];
  else dispatch_async(dispatch_get_main_queue(), ^{ [link invalidate]; });
}
}  // namespace

std::pair<int, int> IOSNativeDisplaySize() {
  @autoreleasepool {
    const CGSize size = UIScreen.mainScreen.nativeBounds.size;
    return {int(std::max(size.width, size.height)), int(std::min(size.width, size.height))};
  }
}

ui::PortraitViewport IOSWindowViewport(void* native_window) {
  @autoreleasepool {
    UIWindow* window = (__bridge UIWindow*)native_window;
    if (!window) return {};
    const CGSize size = window.bounds.size;
    const UIEdgeInsets insets = window.safeAreaInsets;
    return {float(size.width), float(size.height), float(insets.left), float(insets.top),
            float(size.width - insets.left - insets.right),
            float(size.height - insets.top - insets.bottom)};
  }
}

IOSRefreshRateHint::~IOSRefreshRateHint() {
  InvalidateRefreshHint(display_link_);
}

void IOSRefreshRateHint::Update(void* native_window, int fps_limit) {
  @autoreleasepool {
    UIWindow* window = (__bridge UIWindow*)native_window;
    UIScreen* screen = window.windowScene.screen;
    const auto identity = (__bridge const void*)screen;
    const int maximum = int(screen.maximumFramesPerSecond);
    const int preferred = fps_limit > 0 ? std::min(fps_limit, maximum) : maximum;
    if (identity == screen_ && preferred == preferred_) return;
    screen_ = identity;
    preferred_ = preferred;
    InvalidateRefreshHint(std::exchange(display_link_, nullptr));
    // At 30/60 FPS and on 60 Hz panels, use the system's normal display cadence.
    if (preferred > 60) {
      RBBLitzRefreshHintTarget* target = [RBBLitzRefreshHintTarget new];
      CADisplayLink* link = [screen displayLinkWithTarget:target selector:@selector(displayTick:)];
      link.preferredFrameRateRange = CAFrameRateRangeMake(60, preferred, preferred);
      [link addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
      display_link_ = (__bridge_retained void*)link;
    }
    if (screen)
      REXLOG_INFO("ios_display: maximum refresh={} Hz, high refresh request={} Hz",
                  maximum, display_link_ ? preferred : 0);
  }
}
}
