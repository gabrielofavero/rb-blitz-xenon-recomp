// SPDX-License-Identifier: GPL-2.0-only
#include "platform/ios_display.h"
#include "platform/mobile_window_geometry.h"
#include <algorithm>
#include <cmath>
#import <QuartzCore/QuartzCore.h>
#import <UIKit/UIKit.h>

namespace rb_blitz::platform {
namespace {
MobileOrientation SceneOrientation(UIWindowScene* scene) {
  UIInterfaceOrientation orientation;
  if (@available(iOS 26.0, *)) orientation = scene.effectiveGeometry.interfaceOrientation;
  else orientation = scene.interfaceOrientation;
  switch (orientation) {
    case UIInterfaceOrientationPortrait: return MobileOrientation::kPortrait;
    case UIInterfaceOrientationLandscapeLeft: return MobileOrientation::kLandscapeLeft;
    case UIInterfaceOrientationLandscapeRight: return MobileOrientation::kLandscapeRight;
    default: return MobileOrientation::kUnknown;
  }
}

bool MatchesPhoneOrientation(UIWindow* window, CGSize size, MobileOrientation orientation) {
  if (size.width <= 0 || size.height <= 0 || orientation == MobileOrientation::kUnknown)
    return false;
  // A windowed iPad scene can have an aspect independent of device rotation.
  return window.traitCollection.userInterfaceIdiom != UIUserInterfaceIdiomPhone ||
         (size.width != size.height &&
          (size.width < size.height) == (orientation == MobileOrientation::kPortrait));
}
}  // namespace

std::pair<int, int> IOSNativeDisplaySize() {
  @autoreleasepool {
    const CGSize size = UIScreen.mainScreen.nativeBounds.size;
    return {int(std::max(size.width, size.height)), int(std::min(size.width, size.height))};
  }
}

bool CompleteIOSWindowSample(MobileWindowSample& sample, void* native_window,
                             IOSWindowSampleSource source) {
  @autoreleasepool {
    static uintptr_t last_window;
    static __weak CAMetalLayer* last_layer;
    static bool has_layer;
    static uint64_t surface;
    if (last_window != sample.window) {
      last_window = sample.window;
      last_layer = nil;
      has_layer = false;
      ++surface;
    }
    // Inactive callbacks must use the same lifetime sequence as usable geometry.
    // SDL window IDs are allocated independently of the surface lifetime.
    sample.surface = surface;
    sample.transitioning = false;
    UIWindow* window = (__bridge UIWindow*)native_window;
    UIWindowScene* scene = window.windowScene;
    UIView* view = window.rootViewController.viewIfLoaded;
    if (!window || window.hidden || !scene || scene.activationState != UISceneActivationStateForegroundActive ||
        view.window != window) {
      sample.active = false;
      return false;
    }

    // The SDL Vulkan surface is backed by the Metal root view. Its layout
    // can settle after UIKit updates the scene and SDL reports the new size.
    CAMetalLayer* layer = [view.layer isKindOfClass:CAMetalLayer.class] ? (CAMetalLayer*)view.layer : nil;
    if (layer) {
      if (has_layer && last_layer != layer) sample.surface = ++surface;
      last_layer = layer;
      has_layer = true;
    }
    if (has_layer && !layer) {
      sample.active = false;
      return false;
    }
    sample.orientation = SceneOrientation(scene);
    // SDL owns this full-window Metal view. A stale frame can retain its
    // offset or extent even after UIKit returns to the foreground. Wait for
    // UIKit's transition and next layout before sampling the corrected drawable.
    if (sample.active && layer && view.superview && source != IOSWindowSampleSource::kTextInput) {
      const CGRect window_bounds = window.bounds;
      if (!MatchesPhoneOrientation(window, window_bounds.size, sample.orientation) ||
          !CGAffineTransformIsIdentity(view.transform)) {
        sample.transitioning = true;
        return false;
      }
      const CGRect target = view.superview == window
          ? window_bounds : [view.superview convertRect:window_bounds fromView:window];
      if (!CGRectEqualToRect(view.frame, target) || !CGPointEqualToPoint(view.bounds.origin, CGPointZero)) {
        sample.transitioning = true;
        if (window.rootViewController.transitionCoordinator) return false;
        if (source == IOSWindowSampleSource::kRepair) {
          [UIView performWithoutAnimation:^{
            view.bounds = CGRectMake(0, 0, view.bounds.size.width, view.bounds.size.height);
            view.frame = target;
            [view setNeedsLayout];
          }];
        }
        return true;
      }
    }
    const CGRect bounds = view.bounds;
    if (!MatchesPhoneOrientation(window, CGSizeMake(sample.drawable_width, sample.drawable_height),
                                 sample.orientation) ||
        int(bounds.size.width) != sample.logical_width ||
        int(bounds.size.height) != sample.logical_height ||
        (layer && (int(layer.drawableSize.width) != sample.drawable_width ||
                   int(layer.drawableSize.height) != sample.drawable_height))) {
      sample.orientation = MobileOrientation::kUnknown;
      sample.transitioning = true;
      return false;
    }

    // The keyboard covers the game view temporarily. Keep the guest viewport
    // stable while the independently positioned text prompt is open.
    const UIEdgeInsets insets = view.safeAreaInsets;
    sample.safe_x = int(std::ceil(insets.left));
    sample.safe_y = int(std::ceil(insets.top));
    sample.safe_width = int(std::floor(bounds.size.width - insets.right)) - sample.safe_x;
    sample.safe_height = int(std::floor(bounds.size.height - insets.bottom)) - sample.safe_y;
    return false;
  }
}

}
