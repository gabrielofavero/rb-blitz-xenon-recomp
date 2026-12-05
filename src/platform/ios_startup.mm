// SPDX-License-Identifier: GPL-2.0-only
#include "platform/ios_startup.h"

#include <atomic>
#include <string_view>

#include <SDL3/SDL.h>
#include <rex/logging/log_category.h>

#include "fs/atomic_file.h"
#include "hooks/settings_bridge_hooks.h"
#include "localization/catalog.h"
#include "platform/ios_runtime.h"

#import <objc/runtime.h>

NSString* IOSStartupString(std::string_view text) {
  return [[NSString alloc] initWithBytes:text.data() length:text.size()
                                encoding:NSUTF8StringEncoding] ?: @"";
}

NSString* IOSStartupText(std::string_view key) {
  return IOSStartupString(rb_blitz::localization::Text(key));
}

UIWindowScene* IOSStartupScene() {
  UIWindowScene* fallback = nil;
  for (UIScene* scene in UIApplication.sharedApplication.connectedScenes) {
    if (![scene isKindOfClass:UIWindowScene.class] || scene.activationState == UISceneActivationStateUnattached)
      continue;
    if (scene.activationState == UISceneActivationStateForegroundActive) return (UIWindowScene*)scene;
    if (!fallback || scene.activationState == UISceneActivationStateForegroundInactive)
      fallback = (UIWindowScene*)scene;
  }
  return fallback;
}

namespace {
UIColor* FrameColor() { return [UIColor colorWithRed:1 green:.08 blue:.10 alpha:1]; }
UIColor* FrameHighlight() { return [UIColor colorWithRed:1 green:.70 blue:.65 alpha:.95]; }

UILabel* PanelLabel(UIFontTextStyle style) {
  UILabel* label = [UILabel new];
  label.font = [UIFont preferredFontForTextStyle:style];
  label.adjustsFontForContentSizeCategory = YES;
  label.textColor = UIColor.whiteColor;
  label.numberOfLines = 0;
  return label;
}
}

@interface RBBlitzStartupPanel ()
@property(nonatomic, strong, readwrite) UILabel* heading;
@property(nonatomic, strong, readwrite) UILabel* message;
@property(nonatomic, strong, readwrite) UILabel* detail;
@property(nonatomic, strong) UIView* panel;
@property(nonatomic, strong) NSArray<CAShapeLayer*>* rails;
@property(nonatomic, strong) UIScrollView* scroll;
@property(nonatomic, strong) UIStackView* actions;
@property(nonatomic, strong) UIProgressView* progress;
@property(nonatomic, strong) UIActivityIndicatorView* spinner;
@end

@implementation RBBlitzStartupPanel
- (void)viewDidLoad {
  [super viewDidLoad];
  self.view.backgroundColor = [UIColor colorWithWhite:0 alpha:.55];
  self.view.accessibilityViewIsModal = YES;

  self.panel = [UIView new];
  self.panel.backgroundColor = [UIColor colorWithRed:.025 green:.015 blue:.02 alpha:.98];
  self.panel.layer.cornerRadius = 10;
  self.panel.translatesAutoresizingMaskIntoConstraints = NO;
  [self.view addSubview:self.panel];
  NSMutableArray<CAShapeLayer*>* rails = [NSMutableArray new];
  for (NSUInteger index = 0; index < 3; ++index) {
    CAShapeLayer* rail = [CAShapeLayer layer];
    rail.fillColor = UIColor.clearColor.CGColor;
    rail.strokeColor = FrameHighlight().CGColor;
    rail.lineWidth = .75;
    rail.shadowColor = FrameColor().CGColor;
    rail.shadowRadius = 2.5;
    rail.shadowOffset = CGSizeZero;
    rail.shadowOpacity = 1;
    [self.panel.layer addSublayer:rail];
    [rails addObject:rail];
  }
  self.rails = rails;

  self.scroll = [UIScrollView new];
  self.scroll.translatesAutoresizingMaskIntoConstraints = NO;
  self.scroll.contentInsetAdjustmentBehavior = UIScrollViewContentInsetAdjustmentNever;
  [self.panel addSubview:self.scroll];

  UIStackView* content = [UIStackView new];
  content.axis = UILayoutConstraintAxisVertical;
  content.spacing = 12;
  content.translatesAutoresizingMaskIntoConstraints = NO;
  [self.scroll addSubview:content];
  UILayoutGuide* safe = self.view.safeAreaLayoutGuide;
  UILayoutGuide* frame = self.scroll.frameLayoutGuide;
  UILayoutGuide* scrollContent = self.scroll.contentLayoutGuide;
  NSLayoutConstraint* preferredWidth = [self.panel.widthAnchor constraintEqualToAnchor:safe.widthAnchor constant:-32];
  preferredWidth.priority = UILayoutPriorityDefaultHigh;
  NSLayoutConstraint* preferredHeight = [frame.heightAnchor constraintEqualToAnchor:content.heightAnchor];
  preferredHeight.priority = UILayoutPriorityDefaultLow - 1;
  [NSLayoutConstraint activateConstraints:@[
    [self.panel.centerXAnchor constraintEqualToAnchor:safe.centerXAnchor],
    [self.panel.centerYAnchor constraintEqualToAnchor:safe.centerYAnchor],
    [self.panel.widthAnchor constraintLessThanOrEqualToConstant:500],
    [self.panel.widthAnchor constraintLessThanOrEqualToAnchor:safe.widthAnchor constant:-32],
    [self.panel.topAnchor constraintGreaterThanOrEqualToAnchor:safe.topAnchor constant:12],
    [self.panel.bottomAnchor constraintLessThanOrEqualToAnchor:safe.bottomAnchor constant:-12],
    preferredWidth, preferredHeight,
    [self.scroll.leadingAnchor constraintEqualToAnchor:self.panel.leadingAnchor constant:22],
    [self.scroll.trailingAnchor constraintEqualToAnchor:self.panel.trailingAnchor constant:-22],
    [self.scroll.topAnchor constraintEqualToAnchor:self.panel.topAnchor constant:22],
    [self.scroll.bottomAnchor constraintEqualToAnchor:self.panel.bottomAnchor constant:-22],
    [content.widthAnchor constraintEqualToAnchor:frame.widthAnchor],
    [content.leadingAnchor constraintEqualToAnchor:scrollContent.leadingAnchor],
    [content.trailingAnchor constraintEqualToAnchor:scrollContent.trailingAnchor],
    [content.topAnchor constraintEqualToAnchor:scrollContent.topAnchor],
    [content.bottomAnchor constraintEqualToAnchor:scrollContent.bottomAnchor],
  ]];

  self.heading = PanelLabel(UIFontTextStyleTitle1);
  self.heading.accessibilityTraits |= UIAccessibilityTraitHeader;
  [content addArrangedSubview:self.heading];
  self.message = PanelLabel(UIFontTextStyleBody);
  [content addArrangedSubview:self.message];
  self.detail = PanelLabel(UIFontTextStyleFootnote);
  self.detail.textColor = [UIColor colorWithRed:.94 green:.92 blue:.91 alpha:1];
  [content addArrangedSubview:self.detail];
  self.progress = [UIProgressView new];
  self.progress.progressTintColor = FrameHighlight();
  self.progress.trackTintColor = [UIColor colorWithRed:.24 green:.14 blue:.20 alpha:1];
  [content addArrangedSubview:self.progress];
  self.spinner = [[UIActivityIndicatorView alloc] initWithActivityIndicatorStyle:UIActivityIndicatorViewStyleMedium];
  self.spinner.color = FrameHighlight();
  [content addArrangedSubview:self.spinner];
  self.actions = [UIStackView new];
  self.actions.axis = UILayoutConstraintAxisVertical;
  self.actions.spacing = 8;
  [content addArrangedSubview:self.actions];
  [self hideProgress];
}

- (void)viewDidLayoutSubviews {
  [super viewDidLayoutSubviews];
  [CATransaction begin];
  [CATransaction setDisableActions:YES];
  for (NSUInteger index = 0; index < self.rails.count; ++index) {
    CGFloat inset = 2 + index * 3;
    CGRect rect = CGRectInset(self.panel.bounds, inset, inset);
    if (CGRectIsEmpty(rect)) continue;
    CAShapeLayer* rail = self.rails[index];
    rail.frame = self.panel.bounds;
    rail.path = [UIBezierPath bezierPathWithRoundedRect:rect cornerRadius:8 - index * 2].CGPath;
  }
  [CATransaction commit];
}

- (void)clearActions {
  for (UIView* action in self.actions.arrangedSubviews) [action removeFromSuperview];
  self.actions.hidden = YES;
  [self.scroll setContentOffset:CGPointZero animated:NO];
}

- (UIButton*)addAction:(NSString*)title selector:(SEL)selector {
  UIButtonConfiguration* config = UIButtonConfiguration.filledButtonConfiguration;
  config.title = title;
  config.titleLineBreakMode = NSLineBreakByWordWrapping;
  config.baseForegroundColor = UIColor.whiteColor;
  config.cornerStyle = UIButtonConfigurationCornerStyleSmall;
  config.contentInsets = NSDirectionalEdgeInsetsMake(12, 10, 12, 10);
  config.titleTextAttributesTransformer = ^NSDictionary*(NSDictionary* attributes) {
    NSMutableDictionary* styled = [attributes mutableCopy];
    styled[NSFontAttributeName] = [UIFont preferredFontForTextStyle:UIFontTextStyleBody];
    return styled;
  };
  UIButton* button = [UIButton buttonWithConfiguration:config primaryAction:nil];
  button.titleLabel.adjustsFontForContentSizeCategory = YES;
  button.configurationUpdateHandler = ^(UIButton* action) {
    UIButtonConfiguration* updated = action.configuration;
    if (action.highlighted) updated.baseBackgroundColor = [UIColor colorWithRed:.24 green:.14 blue:.20 alpha:1];
    else if (action.focused) updated.baseBackgroundColor = [UIColor colorWithRed:.40 green:.21 blue:.29 alpha:1];
    else updated.baseBackgroundColor = [UIColor colorWithRed:.18 green:.12 blue:.16 alpha:1];
    action.configuration = updated;
  };
  [button setNeedsUpdateConfiguration];
  [button addTarget:self action:selector forControlEvents:UIControlEventPrimaryActionTriggered];
  [button.heightAnchor constraintGreaterThanOrEqualToConstant:48].active = YES;
  [self.actions addArrangedSubview:button];
  self.actions.hidden = NO;
  return button;
}

- (NSArray<id<UIFocusEnvironment>>*)preferredFocusEnvironments {
  return self.actions.hidden ? @[] : self.actions.arrangedSubviews;
}

- (void)hideProgress {
  self.progress.hidden = YES;
  [self.spinner stopAnimating];
}

- (void)showIndeterminateProgress {
  self.progress.hidden = YES;
  [self.spinner startAnimating];
}

- (void)showProgress:(float)progress {
  [self.spinner stopAnimating];
  self.progress.hidden = NO;
  self.progress.progress = progress;
}
@end

namespace {
NSString* const kAdvancedShortcut = @"io.github.gabrielofavero.rbblitz.advanced";
enum class SettingsRequest { kRestoreDefaults, kEnablePerformancePlus };

std::string_view RequestLabel(SettingsRequest action) {
  return action == SettingsRequest::kRestoreDefaults ? "recomp.xbox.app_mode.restore_default"
                                                     : "recomp.setup.enable_performance_plus";
}

bool g_startup_checked = false;
UIWindowScene* __weak g_cold_advanced_scene;
UIWindow* g_advanced_window;
UIWindow* __weak g_previous_window;
UIInterfaceOrientation g_previous_orientation;
std::atomic<bool> g_advanced_active{false};

std::filesystem::path RestoreRequestPath() {
  NSURL* directory = [NSFileManager.defaultManager URLsForDirectory:NSApplicationSupportDirectory
      inDomains:NSUserDomainMask].firstObject;
  return directory ? std::filesystem::path(directory.fileSystemRepresentation) /
                         "Rock Band Blitz" / "settings-restore" : std::filesystem::path{};
}

void DismissAdvanced() {
  UIWindow* previous = g_previous_window;
  g_advanced_window.hidden = YES;
  g_advanced_window = nil;
  g_previous_window = nil;
  if (previous) {
    [previous makeKeyWindow];
    if (g_previous_orientation != UIInterfaceOrientationUnknown)
      rb_blitz::platform::ApplyIOSOrientation((__bridge void*)previous,
                                               UIInterfaceOrientationIsPortrait(g_previous_orientation));
  }
  g_advanced_active = false;
}
}

@interface RBBlitzAdvancedController : RBBlitzStartupPanel
@property(nonatomic) BOOL confirming;
@property(nonatomic) SettingsRequest settingsRequest;
@property(nonatomic) BOOL coldLaunch;
@end

@implementation RBBlitzAdvancedController
- (void)viewDidLoad {
  [super viewDidLoad];
  self.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;
  [self showOptions:IOSStartupText("recomp.setup.advanced_description")];
}

- (UIInterfaceOrientationMask)supportedInterfaceOrientations {
  return UIInterfaceOrientationMaskPortrait;
}

- (void)showOptions:(NSString*)message {
  self.confirming = NO;
  self.heading.text = IOSStartupText("recomp.xbox.app_mode.advanced");
  self.message.text = message;
  self.detail.hidden = YES;
  [self clearActions];
  [self addAction:IOSStartupText(RequestLabel(SettingsRequest::kRestoreDefaults))
          selector:@selector(confirmDefault)];
  [self addAction:IOSStartupText(RequestLabel(SettingsRequest::kEnablePerformancePlus))
          selector:@selector(confirmPerformancePlus)];
  [self addAction:IOSStartupText(self.coldLaunch ? "recomp.setup.continue" : "recomp.setup.done")
          selector:@selector(back)];
  [self setNeedsFocusUpdate];
}

- (void)confirmDefault { [self confirm:SettingsRequest::kRestoreDefaults]; }
- (void)confirmPerformancePlus { [self confirm:SettingsRequest::kEnablePerformancePlus]; }

- (void)confirm:(SettingsRequest)action {
  self.confirming = YES;
  self.settingsRequest = action;
  self.message.text = IOSStartupText(action == SettingsRequest::kRestoreDefaults
      ? "recomp.xbox.app_mode.confirm" : "recomp.setup.confirm_performance_plus");
  [self clearActions];
  [self addAction:IOSStartupText("recomp.setup.cancel") selector:@selector(back)];
  [self addAction:IOSStartupText(RequestLabel(action)) selector:@selector(queueRequest)];
  [self setNeedsFocusUpdate];
}

- (void)queueRequest {
  const auto file = RestoreRequestPath();
  const bool restore_defaults = self.settingsRequest == SettingsRequest::kRestoreDefaults;
  std::string error;
  const bool saved = !file.empty() && rb_blitz::fs::WriteAtomic(
      file, restore_defaults ? "default\n" : "performance_plus\n", &error);
  if (!saved) {
    REXLOG_ERROR("ios_recovery: could not save settings request: {}", error);
    [self showOptions:IOSStartupText(restore_defaults ? "recomp.xbox.app_mode.restore_failed"
                                                      : "recomp.setup.performance_plus_failed")];
  } else if (restore_defaults) {
    [self showOptions:IOSStartupText(self.coldLaunch ? "recomp.setup.restore_on_start"
                                                    : "recomp.setup.restore_on_reopen")];
  } else {
    if (!self.coldLaunch) rb_blitz::settings::bridge::RequestMobilePerformanceApply();
    [self showOptions:IOSStartupText(self.coldLaunch ? "recomp.setup.performance_plus_on_start"
                                                    : "recomp.setup.performance_plus_on_return")];
  }
}

- (void)back {
  if (self.confirming) [self showOptions:IOSStartupText("recomp.setup.advanced_description")];
  else DismissAdvanced();
}

- (NSArray<UIKeyCommand*>*)keyCommands {
  return @[[UIKeyCommand keyCommandWithInput:UIKeyInputEscape modifierFlags:0 action:@selector(back)]];
}
@end

namespace {
void ShowAdvanced(UIWindowScene* scene, bool cold) {
  if (g_advanced_window) return;
  g_previous_window = scene.keyWindow;
  g_previous_orientation = scene.interfaceOrientation;
  g_advanced_active = true;
  RBBlitzAdvancedController* controller = [RBBlitzAdvancedController new];
  controller.coldLaunch = cold;
  UIWindow* window = [[UIWindow alloc] initWithWindowScene:scene];
  window.windowLevel = UIWindowLevelNormal + 2;
  window.opaque = NO;
  window.backgroundColor = UIColor.clearColor;
  window.rootViewController = controller;
  g_advanced_window = window;
  [window makeKeyAndVisible];
  rb_blitz::platform::ApplyIOSOrientation((__bridge void*)window, true);
}

bool IsAdvanced(UIApplicationShortcutItem* item) {
  return [item.type isEqualToString:kAdvancedShortcut];
}

using SceneConnect = void (*)(id, SEL, UIScene*, UISceneSession*, UISceneConnectionOptions*);
SceneConnect g_sdl_scene_connect;

void ConnectScene(id delegate, SEL selector, UIScene* scene, UISceneSession* session,
                  UISceneConnectionOptions* options) {
  if (!g_startup_checked && [scene isKindOfClass:UIWindowScene.class] && IsAdvanced(options.shortcutItem))
    g_cold_advanced_scene = (UIWindowScene*)scene;
  g_sdl_scene_connect(delegate, selector, scene, session, options);
}

void PerformShortcut(id, SEL, UIWindowScene* scene, UIApplicationShortcutItem* item,
                     void (^completion)(BOOL)) {
  const bool handled = IsAdvanced(item);
  if (handled) {
    if (g_startup_checked) ShowAdvanced(scene, false);
    else g_cold_advanced_scene = scene;
  }
  completion(handled);
}
}

namespace rb_blitz::platform {
void InstallIOSQuickActions() {
  // SDL owns the UIKit scene delegate. Preserve its connection handler and add
  // the quick-action callback before UIApplicationMain registers the delegate.
  Class delegate = NSClassFromString(@"SDLUIKitSceneDelegate");
  Method connect = class_getInstanceMethod(delegate, @selector(scene:willConnectToSession:options:));
  if (!connect || !class_addMethod(delegate,
      @selector(windowScene:performActionForShortcutItem:completionHandler:),
      reinterpret_cast<IMP>(PerformShortcut), "v@:@@@?")) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Could not register the Advanced quick action");
    return;
  }
  g_sdl_scene_connect = reinterpret_cast<SceneConnect>(
      method_setImplementation(connect, reinterpret_cast<IMP>(ConnectScene)));
}

bool RunIOSStartupAdvancedMenu() {
  g_startup_checked = true;
  UIWindowScene* scene = g_cold_advanced_scene;
  g_cold_advanced_scene = nil;
  if (!scene) return true;
  if (!SDL_InitSubSystem(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) return false;
  ShowAdvanced(scene, true);
  while (IOSAdvancedMenuActive()) {
    SDL_PumpEvents();
    SDL_Delay(8);
  }
  SDL_QuitSubSystem(SDL_INIT_VIDEO | SDL_INIT_EVENTS);
  return true;
}

bool IOSAdvancedMenuActive() { return g_advanced_active.load(); }

std::filesystem::path IOSSettingsRestoreRequest() { return RestoreRequestPath(); }
}
