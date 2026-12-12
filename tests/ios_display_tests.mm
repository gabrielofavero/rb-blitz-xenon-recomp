// SPDX-License-Identifier: GPL-2.0-only
// Runs in a UIKit application without initializing or linking SDL.
#include "platform/ios_display.h"
#include "platform/mobile_window_geometry.h"
#include "ui/portrait_menu.h"
#include "ui/portrait_viewport.h"
#import <QuartzCore/CAMetalLayer.h>
#import <UIKit/UIKit.h>
#include <cstdio>
#include <cstdlib>

@interface DisplayTestKeyboardGuide : UIKeyboardLayoutGuide
@property(nonatomic) CGRect testFrame;
@end

@implementation DisplayTestKeyboardGuide
- (CGRect)layoutFrame {
  return self.testFrame;
}
@end

@interface DisplayTestView : UIView
@property(nonatomic, strong) DisplayTestKeyboardGuide* testKeyboardGuide;
@end

@implementation DisplayTestView
+ (Class)layerClass { return CAMetalLayer.class; }

- (UIKeyboardLayoutGuide*)keyboardLayoutGuide {
  return self.testKeyboardGuide ?: [super keyboardLayoutGuide];
}
@end

@interface DisplayTestDelegate : UIResponder <UIApplicationDelegate>
@end

@interface DisplayTestSceneDelegate : UIResponder <UIWindowSceneDelegate>
@property(nonatomic, strong) UIWindow* window;
@end

@implementation DisplayTestDelegate
- (BOOL)application:(UIApplication*)application didFinishLaunchingWithOptions:(NSDictionary*)options {
  const auto pixels = rb_blitz::platform::IOSNativeDisplaySize();
  if (pixels.first <= 0 || pixels.second <= 0) std::exit(1);
  return YES;
}

- (UISceneConfiguration*)application:(UIApplication*)application
    configurationForConnectingSceneSession:(UISceneSession*)session
                                      options:(UISceneConnectionOptions*)options {
  auto* config = [[UISceneConfiguration alloc] initWithName:nil sessionRole:session.role];
  config.delegateClass = DisplayTestSceneDelegate.class;
  return config;
}
@end

@implementation DisplayTestSceneDelegate
- (void)scene:(UIScene*)scene willConnectToSession:(UISceneSession*)session
                                options:(UISceneConnectionOptions*)options {
  self.window = [[UIWindow alloc] initWithWindowScene:(UIWindowScene*)scene];
  self.window.rootViewController = [UIViewController new];
  auto* view = [[DisplayTestView alloc] initWithFrame:self.window.bounds];
  view.testKeyboardGuide = [DisplayTestKeyboardGuide new];
  self.window.rootViewController.view = view;
  [self.window makeKeyAndVisible];
}

- (void)sceneDidBecomeActive:(UIScene*)scene {
  dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC), dispatch_get_main_queue(), ^{
    using namespace rb_blitz::platform;
    using namespace rb_blitz::ui;
    const auto pixels = IOSNativeDisplaySize();
    auto* view = (DisplayTestView*)self.window.rootViewController.view;
    const auto bounds = view.bounds.size;
    const CGRect initial_frame = view.frame;
    auto* layer = (CAMetalLayer*)view.layer;
    const CGSize drawable = CGSizeMake(pixels.second, pixels.first);
    layer.drawableSize = drawable;
    MobileWindowSample sample{.window = 17, .surface = 17, .logical_width = int(bounds.width),
                              .logical_height = int(bounds.height),
                              .drawable_width = pixels.second, .drawable_height = pixels.first,
                              .active = true};
    void* native = (__bridge void*)self.window;
    CompleteIOSWindowSample(sample, native);
    const PortraitViewport viewport{float(sample.logical_width), float(sample.logical_height),
                                    float(sample.safe_x), float(sample.safe_y),
                                    float(sample.safe_width), float(sample.safe_height)};
    bool ok = sample.active && sample.surface && sample.orientation == MobileOrientation::kPortrait &&
              viewport.width > 0 && viewport.height > viewport.width &&
              viewport.safe_width > 0 && viewport.safe_height > 0;
    auto stale = sample;
    ++stale.logical_width;
    CompleteIOSWindowSample(stale, native);
    ok &= stale.orientation == MobileOrientation::kUnknown && stale.transitioning;
    MobileWindowGeometryState geometry;
    const auto initial = geometry.Publish(sample);
    ok &= initial.active;
    // Simulate a docked keyboard without focusing a text field. The game
    // should publish the same viewport on both keyboard transitions.
    view.testKeyboardGuide.testFrame =
        CGRectMake(0, bounds.height * .65, bounds.width, bounds.height * .35);
    auto with_keyboard = sample;
    CompleteIOSWindowSample(with_keyboard, native);
    const auto opened = geometry.Publish(with_keyboard);
    ok &= with_keyboard == sample && opened.version == initial.version;
    view.testKeyboardGuide.testFrame = CGRectZero;
    auto after_keyboard = sample;
    CompleteIOSWindowSample(after_keyboard, native);
    const auto closed = geometry.Publish(after_keyboard);
    ok &= after_keyboard == sample && closed.version == initial.version;

    // Geometry can wake up with a stale view origin after an interruption.
    // Observe first, then restore from the live window on the deferred path.
    for (int pass = 1; pass <= 3; ++pass) {
      geometry.Suspend();
      const CGRect displaced = pass == 2
          ? CGRectInset(CGRectOffset(initial_frame, -60, 180), 20, 30)
          : CGRectOffset(initial_frame, -30 * pass, 90 * pass);
      view.frame = displaced;
      if (pass == 3) view.bounds = CGRectOffset(view.bounds, 14, -23);
      auto during_text_input = sample;
      ok &= !CompleteIOSWindowSample(during_text_input, native, IOSWindowSampleSource::kTextInput);
      ok &= CGRectEqualToRect(view.frame, displaced);
      auto detected = sample;
      ok &= CompleteIOSWindowSample(detected, native) && detected.transitioning;
      ok &= !geometry.Publish(detected).active && CGRectEqualToRect(view.frame, displaced);
      auto repair = sample;
      ok &= CompleteIOSWindowSample(repair, native, IOSWindowSampleSource::kRepair);
      ok &= repair.transitioning && CGRectEqualToRect(view.frame, initial_frame);
      ok &= CGPointEqualToPoint(view.bounds.origin, CGPointZero);
      // The SDL resize and Metal drawable updates can arrive separately.
      layer.drawableSize = CGSizeMake(drawable.height, drawable.width);
      auto stale_drawable = sample;
      ok &= !CompleteIOSWindowSample(stale_drawable, native) && stale_drawable.transitioning;
      ok &= !geometry.Publish(stale_drawable).active;
      layer.drawableSize = drawable;
      auto settled = sample;
      CompleteIOSWindowSample(settled, native);
      ok &= settled == sample && geometry.Publish(settled).active;
    }
    auto inactive = sample;
    inactive.surface = inactive.window;
    CompleteIOSWindowSample(inactive, nullptr);
    ok &= !geometry.Publish(inactive).active && inactive.surface == sample.surface;
    auto resumed = sample;
    resumed.surface = resumed.window;
    CompleteIOSWindowSample(resumed, native);
    ok &= geometry.Publish(resumed).active;
    if (ok) {
      const float aspect = viewport.width / viewport.height;
      ok &= std::abs(float(pixels.second) / pixels.first - aspect) < .005f;
      for (float authored : {aspect, 9.f / 16, .75f}) {
        const auto fit = FitPortraitViewport(authored, viewport);
        for (float x : {-240 * authored, 240 * authored})
          for (float z : {-240.f, 240.f}) {
            const float px = viewport.width / 2 + fit.X(x) * viewport.height / 480;
            const float py = viewport.height / 2 - fit.Z(z) * viewport.height / 480;
            ok &= px > viewport.safe_x && px < viewport.safe_x + viewport.safe_width &&
                  py > viewport.safe_y && py < viewport.safe_y + viewport.safe_height;
          }
        // Full measured mesh extents include the pinball and rocket, not just
        // the centered wordmark. Both extremes must stay in the fitted canvas.
        const auto logo = PortraitSplash(authored);
        ok &= -237.4035f * logo.logo_scale >= -240 * authored &&
               262.047f * logo.logo_scale <= 240 * authored;
      }
    }
    std::printf("ios_display: %s; native=%dx%d viewport=%.0fx%.0f safe=%.0f,%.0f %.0fx%.0f\n",
                ok ? "PASS" : "FAIL", pixels.first, pixels.second,
                viewport.width, viewport.height, viewport.safe_x, viewport.safe_y,
                viewport.safe_width, viewport.safe_height);
    std::fflush(stdout);
    std::exit(ok ? 0 : 1);
  });
}
@end

int main(int argc, char** argv) {
  @autoreleasepool {
    return UIApplicationMain(argc, argv, nil, NSStringFromClass(DisplayTestDelegate.class));
  }
}
