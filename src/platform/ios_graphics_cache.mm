// SPDX-License-Identifier: GPL-2.0-only
#include "platform/ios_graphics_cache.h"
#import <Foundation/Foundation.h>

namespace rb_blitz::platform {
std::filesystem::path PrepareIOSGraphicsCache(const std::filesystem::path& user_root,
                                              const std::filesystem::path& cache_root) {
  if (user_root.empty() || cache_root.empty()) return cache_root;
  @autoreleasepool {
    // Keep the excluded directory stable across atomic replacements of individual files.
    const auto root = user_root / "Graphics";
    NSURL* directory = [NSURL fileURLWithFileSystemRepresentation:root.c_str()
                                                        isDirectory:YES relativeToURL:nil];
    NSFileManager* files = NSFileManager.defaultManager;
    NSError* error = nil;
    if (![files createDirectoryAtURL:directory withIntermediateDirectories:YES
                          attributes:nil error:&error] ||
        ![directory setResourceValue:@YES forKey:NSURLIsExcludedFromBackupKey error:&error]) {
      NSLog(@"Unable to prepare persistent graphics storage: %@", error);
      return cache_root;
    }

    // Move the ledger, recipes and driver data as one directory before either
    // preparation or the renderer opens any files. A completed move wins on retry.
    NSURL* destination = [directory URLByAppendingPathComponent:@"shaders" isDirectory:YES];
    if ([files fileExistsAtPath:destination.path]) return root;
    const auto legacy = cache_root / "shaders";
    NSURL* source = [NSURL fileURLWithFileSystemRepresentation:legacy.c_str()
                                                  isDirectory:YES relativeToURL:nil];
    if ([files fileExistsAtPath:source.path] &&
        ![files moveItemAtURL:source toURL:destination error:&error]) {
      if ([files fileExistsAtPath:destination.path]) return root;
      NSLog(@"Unable to migrate graphics storage: %@", error);
      return cache_root;
    }
    return root;
  }
}
}
