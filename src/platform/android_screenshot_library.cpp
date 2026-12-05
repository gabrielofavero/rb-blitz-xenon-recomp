// SPDX-License-Identifier: GPL-2.0-only
#include "platform/screenshot_library.h"

#include <SDL3/SDL_system.h>
#include <jni.h>
#include <limits>

namespace rb_blitz::platform {

void SaveScreenshotToLibrary(std::span<const uint8_t> png, const std::string& filename,
                             void (*finished)(ScreenshotSaveResult)) {
  auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
  if (!env || png.size() > std::numeric_limits<jsize>::max()) {
    finished(ScreenshotSaveResult::kFailed);
    return;
  }
  if (env->PushLocalFrame(4) != JNI_OK) {
    env->ExceptionClear();
    finished(ScreenshotSaveResult::kFailed);
    return;
  }
  bool saved = false;
  const auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
  const auto type = activity ? env->GetObjectClass(activity) : nullptr;
  const auto save = type ? env->GetMethodID(type, "saveResultsScreenshot", "([BLjava/lang/String;)Z") : nullptr;
  if (save) {
    const auto bytes = env->NewByteArray(static_cast<jsize>(png.size()));
    if (bytes) {
      env->SetByteArrayRegion(bytes, 0, static_cast<jsize>(png.size()),
                              reinterpret_cast<const jbyte*>(png.data()));
      if (!env->ExceptionCheck()) {
        const auto name = env->NewStringUTF(filename.c_str());
        if (name) saved = env->CallBooleanMethod(activity, save, bytes, name) == JNI_TRUE;
      }
    }
  }
  if (env->ExceptionCheck()) {
    env->ExceptionClear();
    saved = false;
  }
  env->PopLocalFrame(nullptr);
  finished(saved ? ScreenshotSaveResult::kSaved : ScreenshotSaveResult::kFailed);
}

}  // namespace rb_blitz::platform
