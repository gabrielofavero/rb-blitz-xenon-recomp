// SPDX-License-Identifier: GPL-2.0-only
#include "platform/android_song_import.h"

#include <SDL3/SDL_system.h>
#include <jni.h>

#include <algorithm>
#include <chrono>
#include <exception>
#include <filesystem>
#include <string>

#include "fs/native_song_folders.h"
#include "hooks/dlc.h"
#include "library/song_management_runtime.h"
#include "localization/catalog.h"
#include "platform/android_paths.h"

namespace rb_blitz::platform {

bool OpenAndroidSongImporter() {
  auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
  if (!env) return false;
  auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
  if (!activity) return false;
  const jclass type = env->GetObjectClass(activity);
  const jmethodID open = type ? env->GetMethodID(type, "openSongImporter", "()V") : nullptr;
  if (open) env->CallVoidMethod(activity, open);
  const bool success = open && !env->ExceptionCheck();
  if (env->ExceptionCheck()) env->ExceptionClear();
  if (type) env->DeleteLocalRef(type);
  env->DeleteLocalRef(activity);
  return success;
}

}  // namespace rb_blitz::platform

extern "C" JNIEXPORT jstring JNICALL
Java_org_rbblitz_android_SongImportActivity_gameLocale(JNIEnv* env, jobject) {
  return env->NewStringUTF(rb_blitz::localization::ActiveLocale().data());
}

extern "C" JNIEXPORT jstring JNICALL
Java_org_rbblitz_android_SongImportActivity_publish(JNIEnv* env, jobject activity, jstring java_work) {
  const auto message = [env](std::string_view key) {
    return env->NewStringUTF(rb_blitz::localization::Text(key).data());
  };
  const jclass type = env->GetObjectClass(activity);
  if (!type) return nullptr;
  const jmethodID canceled = env->GetMethodID(type, "isCanceled", "()Z");
  env->DeleteLocalRef(type);
  if (!canceled) return nullptr;
  const char* work_path = env->GetStringUTFChars(java_work, nullptr);
  if (!work_path) return nullptr;
  const std::filesystem::path work(work_path);
  env->ReleaseStringUTFChars(java_work, work_path);
  try {
    const auto content = work / "content";
    auto library = rb_blitz::fs::ScanDlcLibraries({content});
    rb_blitz::fs::AppendNativeSongFolders({content}, work / "validation", library);
    const bool has_song = std::ranges::any_of(library.items, [](const auto& item) {
      return rb_blitz::library::ReadPackage(item.host_path).has_value();
    });
    const bool stopped = env->CallBooleanMethod(activity, canceled);
    if (env->ExceptionCheck()) return nullptr;
    if (stopped) return message("recomp.setup.song_import_canceled");
    if (!has_song) return message("recomp.setup.no_compatible_songs");

    const auto root = rb_blitz::platform::AndroidAppPaths().user / "DLCs" / "Imported";
    std::filesystem::create_directories(root);
    const auto tick = std::chrono::system_clock::now().time_since_epoch().count();
    const auto installed = root / std::to_string(tick);
    if (std::filesystem::exists(installed)) {
      return message("recomp.setup.song_folder_exists");
    }
    std::filesystem::rename(content, installed);
    rb_blitz::dlc::RefreshAfterStoreInstall();
    return nullptr;
  } catch (const std::exception&) {
    return message("recomp.setup.song_install_failed");
  }
}
