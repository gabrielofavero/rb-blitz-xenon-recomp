// SPDX-License-Identifier: GPL-2.0-only
#include "store/store_http.h"
#include "store/store_transfer.h"

#include <SDL3/SDL_system.h>
#include <jni.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <limits>

namespace rb_blitz::store {
namespace {

using Headers = std::vector<std::pair<std::string, std::string>>;

struct Exchange {
  HttpResponse response;
  std::size_t limit = 0;
  const TransferReceiver* receiver = nullptr;
};

std::string Lower(std::string text) {
  for (char& c : text)
    if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
  return text;
}

std::string JavaString(JNIEnv& env, jstring value) {
  if (!value) return {};
  const auto* bytes = env.GetStringUTFChars(value, nullptr);
  if (!bytes) return {};
  std::string result(bytes);
  env.ReleaseStringUTFChars(value, bytes);
  return result;
}

bool JavaFailed(JNIEnv& env) {
  if (!env.ExceptionCheck()) return false;
  env.ExceptionClear();
  return true;
}

jclass TransportClass(JNIEnv& env) {
  const auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
  if (!activity) return nullptr;
  // Worker threads attached to SDL start with the bootstrap class loader.
  const auto context_class = env.FindClass("android/content/Context");
  if (!context_class) return nullptr;
  const auto get_loader = env.GetMethodID(context_class, "getClassLoader", "()Ljava/lang/ClassLoader;");
  if (!get_loader) return nullptr;
  const auto loader = env.CallObjectMethod(activity, get_loader);
  if (JavaFailed(env) || !loader) return nullptr;
  const auto loader_class = env.FindClass("java/lang/ClassLoader");
  if (!loader_class) return nullptr;
  const auto load_class = env.GetMethodID(loader_class, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;");
  if (!load_class) return nullptr;
  const auto name = env.NewStringUTF("org.rbblitz.android.StoreTransport");
  return name ? static_cast<jclass>(env.CallObjectMethod(loader, load_class, name)) : nullptr;
}

std::string ExchangeHttps(std::string_view url, std::optional<std::string_view> body,
                          const Headers& headers, const HttpOptions& options, int total_ms,
                          Exchange& exchange) {
  auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
  if (!env) return "Android JNI is unavailable";
  if (env->PushLocalFrame(24) != JNI_OK) {
    JavaFailed(*env);
    return "cannot allocate Android JNI references";
  }
  const auto result = [&]() -> std::string {
    if (url.find('\0') != std::string_view::npos ||
        (body && body->size() > static_cast<std::size_t>(std::numeric_limits<jsize>::max())) ||
        headers.size() > static_cast<std::size_t>(std::numeric_limits<jsize>::max() / 2))
      return "invalid Android HTTP request";
    const auto transport = TransportClass(*env);
    if (JavaFailed(*env) || !transport) return "Android HTTP transport is unavailable";
    const auto send = env->GetStaticMethodID(transport, "send",
        "(Ljava/lang/String;[B[Ljava/lang/String;Ljava/lang/String;IIIJ)Ljava/lang/String;");
    if (!send) return "Android HTTP transport entry point is unavailable";
    const auto jurl = env->NewStringUTF(std::string(url).c_str());
    if (!jurl) return "cannot allocate Android HTTP URL";
    const auto string_class = env->FindClass("java/lang/String");
    if (!string_class) return "Android string class is unavailable";
    const auto jheaders = env->NewObjectArray(static_cast<jsize>(headers.size() * 2), string_class, nullptr);
    if (!jheaders) return "cannot allocate Android HTTP headers";
    jsize index = 0;
    for (const auto& [key, value] : headers) {
      for (const auto* part : {&key, &value}) {
        const auto item = env->NewStringUTF(part->c_str());
        if (!item) return "cannot allocate Android HTTP header";
        env->SetObjectArrayElement(jheaders, index++, item);
        env->DeleteLocalRef(item);
        if (env->ExceptionCheck()) return "cannot set Android HTTP header";
      }
    }
    jbyteArray payload = nullptr;
    if (body) {
      payload = env->NewByteArray(static_cast<jsize>(body->size()));
      if (!payload) return "cannot allocate Android HTTP body";
      if (!body->empty())
        env->SetByteArrayRegion(payload, 0, static_cast<jsize>(body->size()),
                                reinterpret_cast<const jbyte*>(body->data()));
      if (env->ExceptionCheck()) return "cannot set Android HTTP body";
    }
    const auto agent = options.user_agent ? std::string(options.user_agent,
        options.user_agent + std::char_traits<wchar_t>::length(options.user_agent)) : std::string{};
    const auto jagent = env->NewStringUTF(agent.c_str());
    if (!jagent) return "cannot allocate Android HTTP user agent";
    auto failure = static_cast<jstring>(env->CallStaticObjectMethod(transport, send, jurl, payload,
        jheaders, jagent, std::max(1, options.connect_timeout_ms),
        std::max(1, options.receive_timeout_ms), total_ms,
        static_cast<jlong>(reinterpret_cast<std::intptr_t>(&exchange))));
    if (JavaFailed(*env)) return "Android HTTP transport failed";
    return JavaString(*env, failure);
  }();
  JavaFailed(*env);
  env->PopLocalFrame(nullptr);
  return result;
}

HttpResponse Request(std::string_view url, std::optional<std::string_view> body,
                     const Headers& headers, const HttpOptions& options) {
  Exchange exchange;
  exchange.limit = options.max_body_bytes;
  const auto total = static_cast<std::int64_t>(options.connect_timeout_ms) +
                     options.send_timeout_ms + options.receive_timeout_ms;
  const auto failure = ExchangeHttps(url, body, headers, options,
      static_cast<int>(std::clamp<std::int64_t>(total, 1, std::numeric_limits<int>::max())), exchange);
  if (!failure.empty()) exchange.response.error = failure;
  if (exchange.response.status <= 0 && exchange.response.error.empty())
    exchange.response.error = "no HTTP status line";
  exchange.response.ok = exchange.response.error.empty();
  return std::move(exchange.response);
}

std::string Value(const HttpResponse& response, std::string_view name) {
  const auto* header = response.Find(name);
  return header ? header->value : std::string{};
}

}  // namespace

extern "C" JNIEXPORT jboolean JNICALL Java_org_rbblitz_android_StoreTransport_receiveHead(
    JNIEnv* env, jclass, jlong context, jint status, jobjectArray headers) {
  auto& exchange = *reinterpret_cast<Exchange*>(static_cast<std::intptr_t>(context));
  try {
    auto& response = exchange.response;
    response.status = status;
    const auto count = env->GetArrayLength(headers);
    for (jsize i = 0; i + 1 < count; i += 2) {
      const auto key = static_cast<jstring>(env->GetObjectArrayElement(headers, i));
      if (env->ExceptionCheck()) return JNI_FALSE;
      const auto value = static_cast<jstring>(env->GetObjectArrayElement(headers, i + 1));
      if (env->ExceptionCheck()) return JNI_FALSE;
      response.headers.push_back({Lower(JavaString(*env, key)), JavaString(*env, value)});
      env->DeleteLocalRef(key);
      env->DeleteLocalRef(value);
      if (env->ExceptionCheck()) return JNI_FALSE;
    }
    if (!exchange.receiver) return JNI_TRUE;
    TransferHead head;
    head.status = status;
    const auto length = Value(response, "content-length");
    std::int64_t bytes = 0;
    const auto end = length.data() + length.size();
    const auto parsed = std::from_chars(length.data(), end, bytes);
    if (parsed.ec == std::errc{} && parsed.ptr == end && bytes > 0) head.content_length = bytes;
    head.content_type = Lower(Value(response, "content-type"));
    head.content_disposition = Value(response, "content-disposition");
    head.content_encoding = Value(response, "content-encoding");
    head.location = Value(response, "location");
    head.retry_after = Value(response, "retry-after");
    const bool accepted = !exchange.receiver->on_head || exchange.receiver->on_head(head);
    return accepted && status == 200 ? JNI_TRUE : JNI_FALSE;
  } catch (...) {
    exchange.response.error = "cannot process Android HTTP response";
    return JNI_FALSE;
  }
}

extern "C" JNIEXPORT jboolean JNICALL Java_org_rbblitz_android_StoreTransport_receiveData(
    JNIEnv* env, jclass, jlong context, jbyteArray data, jint size) {
  auto& exchange = *reinterpret_cast<Exchange*>(static_cast<std::intptr_t>(context));
  std::array<std::uint8_t, 65536> bytes;
  if (size < 0 || std::size_t(size) > bytes.size()) return JNI_FALSE;
  env->GetByteArrayRegion(data, 0, size, reinterpret_cast<jbyte*>(bytes.data()));
  if (env->ExceptionCheck()) return JNI_FALSE;
  try {
    if (exchange.receiver)
      return !exchange.receiver->on_data || exchange.receiver->on_data({bytes.data(), std::size_t(size)});
    if (std::size_t(size) > exchange.limit - exchange.response.body.size()) {
      exchange.response.error = "HTTP body exceeds the configured limit";
      return JNI_FALSE;
    }
    exchange.response.body.append(reinterpret_cast<const char*>(bytes.data()), size);
    return JNI_TRUE;
  } catch (...) {
    exchange.response.error = "cannot process Android HTTP body";
    return JNI_FALSE;
  }
}

const HttpHeader* HttpResponse::Find(std::string_view name) const {
  const auto key = Lower(std::string(name));
  const auto found = std::find_if(headers.begin(), headers.end(),
      [&](const HttpHeader& header) { return header.name == key; });
  return found == headers.end() ? nullptr : &*found;
}

HttpResponse PostForm(std::string_view url, std::string_view body, const Headers& headers,
                      const HttpOptions& options) {
  return Request(url, body, headers, options);
}

HttpResponse Get(std::string_view url, const Headers& headers, const HttpOptions& options) {
  return Request(url, std::nullopt, headers, options);
}

std::optional<int> RetryAfterSeconds(const HttpResponse& response) {
  const auto text = Value(response, "retry-after");
  int seconds = 0;
  const auto end = text.data() + text.size();
  const auto parsed = std::from_chars(text.data(), end, seconds);
  if (parsed.ec != std::errc{} || parsed.ptr != end || seconds < 0 || seconds > 1000000)
    return std::nullopt;
  return seconds;
}

TransferFn PlatformTransfer() {
  return [](std::string_view url, const TransferReceiver& receiver) -> TransferResult {
    Exchange exchange;
    exchange.receiver = &receiver;
    auto failure = ExchangeHttps(url, std::nullopt, {}, {}, 30 * 60 * 1000, exchange);
    if (failure.empty()) failure = std::move(exchange.response.error);
    if (failure.empty() && exchange.response.status <= 0) failure = "no HTTP status line";
    return {failure.empty(), std::move(failure)};
  };
}

}  // namespace rb_blitz::store
