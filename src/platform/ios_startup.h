// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <filesystem>
#include <string_view>

namespace rb_blitz::platform {
void InstallIOSQuickActions();
bool RunIOSStartupAdvancedMenu();
bool IOSAdvancedMenuActive();
std::filesystem::path IOSSettingsRestoreRequest();
}

#ifdef __OBJC__
#import <UIKit/UIKit.h>

NSString* IOSStartupText(std::string_view key);
NSString* IOSStartupString(std::string_view text);
UIWindowScene* IOSStartupScene();

@interface RBBlitzStartupPanel : UIViewController
@property(nonatomic, strong, readonly) UILabel* heading;
@property(nonatomic, strong, readonly) UILabel* message;
@property(nonatomic, strong, readonly) UILabel* detail;
- (void)clearActions;
- (UIButton*)addAction:(NSString*)title selector:(SEL)selector;
- (void)hideProgress;
- (void)showIndeterminateProgress;
- (void)showProgress:(float)progress;
@end
#endif
