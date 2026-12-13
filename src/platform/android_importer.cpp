// SPDX-License-Identifier: GPL-2.0-only
#include <jni.h>
#include <sys/stat.h>

#include <exception>
#include <string>
#include <utility>

#include "fs/local_save.h"
#include "import_session.h"
#include "localization/catalog.h"

namespace {
namespace setup = rb_blitz::installer::ios;
namespace portable = rb_blitz::installer::portable;

std::string String(JNIEnv* env, jstring value) {
  if (!value) return {};
  const char* text = env->GetStringUTFChars(value, nullptr);
  if (!text) return {};
  std::string result(text);
  env->ReleaseStringUTFChars(value, text);
  return result;
}

setup::ImportSessionConfig AndroidConfig() {
  auto config = setup::EmbeddedImportSessionConfig();
  config.marker_name = ".android-import-v1";
  config.marker_magic = "rb-blitz-android-import";
  config.verified_file_identity = [](const std::filesystem::path& path)
      -> std::optional<setup::VerifiedFileIdentity> {
    struct stat info {};
    if (lstat(path.c_str(), &info) != 0 || !S_ISREG(info.st_mode) || info.st_size < 0) {
      return std::nullopt;
    }
    return setup::VerifiedFileIdentity{
        static_cast<std::uint64_t>(info.st_dev), static_cast<std::uint64_t>(info.st_ino),
        static_cast<std::uint64_t>(info.st_size), info.st_mtim.tv_sec, info.st_mtim.tv_nsec,
        info.st_ctim.tv_sec, info.st_ctim.tv_nsec};
  };
  return config;
}

jobjectArray Result(JNIEnv* env, const setup::ImportSession* session,
                    std::string_view message, std::string_view warning = {}) {
  jclass string_class = env->FindClass("java/lang/String");
  if (!string_class) return nullptr;
  jobjectArray result = env->NewObjectArray(4, string_class, nullptr);
  if (!result) return nullptr;
  const bool ready = session && session->Ready();
  const bool base = session && session->BaseReady();
  const std::string values[]{ready ? "ready" : base ? "base" : "empty",
      ready && session->Choice() != setup::UltimateChoice::kSkip ? "ultimate" : "retail",
      std::string(message), std::string(warning)};
  for (int i = 0; i < 4; ++i) {
    jstring value = env->NewStringUTF(values[i].c_str());
    if (!value) return nullptr;
    env->SetObjectArrayElement(result, i, value);
    env->DeleteLocalRef(value);
  }
  return result;
}
}  // namespace

extern "C" JNIEXPORT void JNICALL
Java_org_rbblitz_android_NativeSetup_setLocale(JNIEnv* env, jclass, jstring language_tag) {
  namespace localization = rb_blitz::localization;
  const auto tag = String(env, language_tag);
  const auto locale = localization::LocaleForHostTag(tag);
  localization::SetActiveLocale(locale.empty() ? localization::NormalizeLocale(tag) : locale);
}

extern "C" JNIEXPORT jbyteArray JNICALL
Java_org_rbblitz_android_NativeSetup_translation(JNIEnv* env, jclass, jstring key) {
  const auto text = rb_blitz::localization::Text(String(env, key));
  const auto length = static_cast<jsize>(text.size());
  jbyteArray result = env->NewByteArray(length);
  if (result) {
    env->SetByteArrayRegion(result, 0, length, reinterpret_cast<const jbyte*>(text.data()));
  }
  return result;
}

extern "C" JNIEXPORT jobjectArray JNICALL
Java_org_rbblitz_android_NativeSetup_open(JNIEnv* env, jclass, jstring destination) {
  try {
    setup::ImportSession session(String(env, destination), AndroidConfig());
    std::string error;
    session.OpenVerified(&error);
    return Result(env, &session, error);
  } catch (const std::exception& error) {
    return Result(env, nullptr, error.what());
  }
}

extern "C" JNIEXPORT jboolean JNICALL
Java_org_rbblitz_android_NativeSetup_validateSave(JNIEnv* env, jclass, jstring path) {
  try {
    rb_blitz::local_save::Bytes payload;
    return rb_blitz::local_save::Load(String(env, path), payload) ==
        rb_blitz::local_save::LoadResult::Loaded;
  } catch (const std::exception&) {
    return JNI_FALSE;
  }
}

extern "C" JNIEXPORT jstring JNICALL
Java_org_rbblitz_android_NativeSetup_probe(JNIEnv* env, jclass, jstring source) {
  try {
    setup::ImportSession session({}, AndroidConfig());
    std::string error;
    if (session.ProbeSource(String(env, source), &error)) return nullptr;
    return env->NewStringUTF(error.c_str());
  } catch (const std::exception& error) {
    return env->NewStringUTF(error.what());
  }
}

extern "C" JNIEXPORT jobjectArray JNICALL
Java_org_rbblitz_android_NativeSetup_prepare(JNIEnv* env, jclass, jstring destination,
    jstring source, jint operation, jobject worker) {
  try {
    const auto worker_class = env->GetObjectClass(worker);
    const auto progress = env->GetMethodID(worker_class, "onProgress", "(ILjava/lang/String;)V");
    const auto canceled = env->GetMethodID(worker_class, "isCanceled", "()Z");
    const auto download = env->GetMethodID(worker_class, "download",
        "(Ljava/lang/String;JLjava/lang/String;)Ljava/lang/String;");
    if (!progress || !canceled || !download) return nullptr;

    auto config = AndroidConfig();
    config.ultimate.download = [&](const std::filesystem::path& file, const auto& pins,
                                  const portable::ImportCallbacks&, std::string* error) {
      jstring url = env->NewStringUTF(pins.url.c_str());
      jstring target = env->NewStringUTF(file.c_str());
      if (!url || !target) return false;
      auto result = static_cast<jstring>(env->CallObjectMethod(worker, download, url,
          static_cast<jlong>(pins.size), target));
      env->DeleteLocalRef(url);
      env->DeleteLocalRef(target);
      if (env->ExceptionCheck()) return false;
      if (!result) return true;
      *error = String(env, result);
      env->DeleteLocalRef(result);
      return false;
    };
    portable::ImportCallbacks callbacks;
    callbacks.translate = rb_blitz::localization::Text;
    callbacks.cancelled = [&] {
      return env->ExceptionCheck() || env->CallBooleanMethod(worker, canceled);
    };
    callbacks.progress = [&](int percent, std::string_view detail) {
      if (env->ExceptionCheck()) return;
      jstring value = env->NewStringUTF(std::string(detail).c_str());
      if (!value) return;
      env->CallVoidMethod(worker, progress, percent, value);
      env->DeleteLocalRef(value);
    };

    setup::ImportSession session(String(env, destination), std::move(config));
    std::string error, warning;
    if (operation == 0) {
      if (!session.ImportSource(String(env, source), callbacks, &error)) session.Open(nullptr);
    } else {
      const auto choice = operation == 1 ? setup::UltimateChoice::kSkip :
          operation == 2 ? setup::UltimateChoice::kLocal : setup::UltimateChoice::kDownload;
      if (!session.Finish(choice, String(env, source), callbacks, &warning, &error)) session.Open(nullptr);
    }
    return env->ExceptionCheck() ? nullptr : Result(env, &session, error, warning);
  } catch (const std::exception& error) {
    return env->ExceptionCheck() ? nullptr : Result(env, nullptr, error.what());
  }
}
