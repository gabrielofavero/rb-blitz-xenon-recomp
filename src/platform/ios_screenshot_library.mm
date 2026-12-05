// SPDX-License-Identifier: GPL-2.0-only
#include "platform/screenshot_library.h"

#import <Photos/Photos.h>

#include <rex/logging/log_category.h>

namespace rb_blitz::platform {

void SaveScreenshotToLibrary(std::span<const uint8_t> png, const std::string& filename,
                             void (*finished)(ScreenshotSaveResult)) {
  @autoreleasepool {
    NSData* data = [NSData dataWithBytes:png.data() length:png.size()];
    NSString* name = [NSString stringWithUTF8String:filename.c_str()];
    void (^save)(PHAuthorizationStatus) = ^(PHAuthorizationStatus status) {
      if (status != PHAuthorizationStatusAuthorized && status != PHAuthorizationStatusLimited) {
        finished(ScreenshotSaveResult::kAccessDenied);
        return;
      }
      [PHPhotoLibrary.sharedPhotoLibrary performChanges:^{
        PHAssetResourceCreationOptions* options = [[PHAssetResourceCreationOptions alloc] init];
        options.originalFilename = name;
        [[PHAssetCreationRequest creationRequestForAsset] addResourceWithType:PHAssetResourceTypePhoto
                                                                         data:data options:options];
      } completionHandler:^(BOOL success, NSError* error) {
        if (error) REXLOG_ERROR("screenshots: Photos save failed ({}:{})", error.domain.UTF8String,
                                static_cast<long>(error.code));
        finished(success ? ScreenshotSaveResult::kSaved : ScreenshotSaveResult::kFailed);
      }];
    };
    const auto status = [PHPhotoLibrary authorizationStatusForAccessLevel:PHAccessLevelAddOnly];
    if (status == PHAuthorizationStatusNotDetermined) {
      dispatch_async(dispatch_get_main_queue(), ^{
        [PHPhotoLibrary requestAuthorizationForAccessLevel:PHAccessLevelAddOnly handler:save];
      });
    } else {
      save(status);
    }
  }
}

}  // namespace rb_blitz::platform
