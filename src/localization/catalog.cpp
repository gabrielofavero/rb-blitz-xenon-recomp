// SPDX-License-Identifier: GPL-2.0-only
#include "localization/catalog.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <iterator>
#include <mutex>
#include <set>
#include <string>
#include <utility>

namespace rb_blitz::localization {
namespace {

struct Entry {
  std::string_view key;
  std::array<std::string_view, kLocales.size()> values;
};

constexpr Entry kCatalog[] = {
#include "translation_catalog.inc"
};

// XLanguage IDs, in the same order as kLocales.
constexpr std::array<uint32_t, kLocales.size()> kLanguages{1, 4, 3, 6, 5, 9};
constexpr std::array<std::string_view, kLocales.size()> kHostTags{
    "en", "fr", "de", "it", "es", "pt"};
std::atomic<size_t> active_locale{0};

size_t LocaleIndex(std::string_view locale) {
  if (locale == "mex") locale = "esl";
  const auto entry = std::ranges::find(kLocales, locale);
  return entry == kLocales.end() ? 0 : static_cast<size_t>(entry - kLocales.begin());
}

char LowerAscii(char c) {
  return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c;
}

void ReportMissing(std::string_view locale, std::string_view key) {
  static std::mutex mutex;
  static std::set<std::pair<std::string, std::string>> diagnosed;
  const std::lock_guard lock(mutex);
  if (diagnosed.emplace(locale, key).second) {
    std::fprintf(stderr, "Missing translation %.*s/%.*s\n", static_cast<int>(locale.size()),
                 locale.data(), static_cast<int>(key.size()), key.data());
  }
}

}  // namespace

uint32_t LanguageId(std::string_view preference) {
  return preference == "auto" ? 0 : kLanguages[LocaleIndex(preference)];
}

std::string_view LocaleForLanguageId(uint32_t language) {
  const auto entry = std::ranges::find(kLanguages, language);
  return entry == kLanguages.end() ? kLocales.front() : kLocales[entry - kLanguages.begin()];
}

std::string_view NormalizeLocale(std::string_view locale) {
  return kLocales[LocaleIndex(locale)];
}

std::string_view LocaleForHostTag(std::string_view tag) {
  tag = tag.substr(0, tag.find_first_of("-_.@"));
  if (tag.size() != 2) return {};
  const char lower[] = {LowerAscii(tag[0]), LowerAscii(tag[1])};
  const auto entry = std::ranges::find(kHostTags, std::string_view(lower, sizeof lower));
  return entry == kHostTags.end() ? std::string_view{} : kLocales[entry - kHostTags.begin()];
}

void SetActiveLocale(std::string_view locale) {
  active_locale.store(LocaleIndex(locale), std::memory_order_relaxed);
}

std::string_view ActiveLocale() {
  return kLocales[active_locale.load(std::memory_order_relaxed)];
}

std::string_view Find(std::string_view locale, std::string_view key) {
  const auto entry = std::ranges::lower_bound(kCatalog, key, {}, &Entry::key);
  if (entry == std::end(kCatalog) || entry->key != key) return {};
  return entry->values[LocaleIndex(locale)];
}

std::string_view Text(std::string_view locale, std::string_view key) {
  locale = NormalizeLocale(locale);
  if (const auto value = Find(locale, key); !value.empty()) return value;
  ReportMissing(locale, key);
  if (const auto english = Find(kLocales.front(), key); !english.empty()) return english;
  return "";
}

std::string_view Text(std::string_view key) {
  return Text(ActiveLocale(), key);
}

}  // namespace rb_blitz::localization
