// SPDX-License-Identifier: GPL-2.0-only
#import <Foundation/Foundation.h>
#include "check.h"
#include "platform/ios_graphics_cache.h"
#include <fstream>

int main() {
  @autoreleasepool {
    using namespace rb_blitz::test;
    using rb_blitz::platform::PrepareIOSGraphicsCache;
    namespace fs = std::filesystem;
    const auto fixture = fs::temp_directory_path() / NSUUID.UUID.UUIDString.UTF8String;
    const auto user = fixture / "Application Support" / "rb_blitz";
    const auto cache = fixture / "Caches" / "rb_blitz";
    const auto graphics = user / "Graphics";
    const auto legacy = cache / "shaders";
    const auto shaders = graphics / "shaders";

    BeginCase("Migrate the complete shader tree and exclude it from backups");
    fs::create_directories(legacy / "shareable");
    fs::create_directories(legacy / "local");
    std::ofstream(legacy / "preparation-state.json") << "ledger";
    std::ofstream(legacy / "shareable" / "recipes") << "recipes";
    std::ofstream(legacy / "local" / "pipeline") << "driver";
    std::ofstream(cache / "dlc-library-identities.cache") << "dlc";
    CHECK_TRUE(PrepareIOSGraphicsCache(user, cache) == graphics);
    CHECK_FALSE(fs::exists(legacy));
    CHECK_TRUE(fs::exists(shaders / "preparation-state.json"));
    CHECK_TRUE(fs::exists(shaders / "shareable" / "recipes"));
    CHECK_TRUE(fs::exists(shaders / "local" / "pipeline"));
    CHECK_TRUE(fs::exists(cache / "dlc-library-identities.cache"));
    NSURL* directory = [NSURL fileURLWithFileSystemRepresentation:graphics.c_str()
                                                        isDirectory:YES relativeToURL:nil];
    NSNumber* excluded = nil;
    CHECK_TRUE([directory getResourceValue:&excluded forKey:NSURLIsExcludedFromBackupKey error:nil]);
    CHECK_TRUE(excluded.boolValue);

    BeginCase("A second launch keeps the persistent cache even if a legacy copy reappears");
    fs::create_directories(legacy);
    std::ofstream(legacy / "preparation-state.json") << "old";
    CHECK_TRUE(PrepareIOSGraphicsCache(user, cache) == graphics);
    CHECK_TRUE(fs::file_size(shaders / "preparation-state.json") == 6);
    CHECK_TRUE(fs::exists(legacy / "preparation-state.json"));

    BeginCase("A fresh install can create shader storage in the persistent root");
    CHECK_TRUE(PrepareIOSGraphicsCache(fixture / "fresh", fixture / "empty") ==
               fixture / "fresh" / "Graphics");
    CHECK_TRUE(fs::is_directory(fixture / "fresh" / "Graphics"));

    BeginCase("A blocked destination leaves the old cache available");
    std::ofstream(fixture / "blocked") << "file";
    CHECK_TRUE(PrepareIOSGraphicsCache(fixture / "blocked", cache) == cache);
    CHECK_TRUE(fs::exists(legacy / "preparation-state.json"));
    fs::remove_all(fixture);
    return Finish();
  }
}
