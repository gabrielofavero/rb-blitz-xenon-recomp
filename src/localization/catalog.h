// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace rb_blitz::localization {

inline constexpr std::array<std::string_view, 6> kLocales{
    "eng", "fre", "deu", "ita", "esl", "ptb"};
inline constexpr char kGuestLocaleToken[] = "rbbz_active_locale";

// The setting stores "auto" or one of the six guest locale IDs.
uint32_t LanguageId(std::string_view preference);
std::string_view LocaleForLanguageId(uint32_t language);
std::string_view NormalizeLocale(std::string_view locale);
// Returns an empty view for a host tag outside the supported languages.
std::string_view LocaleForHostTag(std::string_view tag);

void SetActiveLocale(std::string_view locale);
std::string_view ActiveLocale();

// Find returns an empty view for an absent key. Text diagnoses an absent key
// and tries English. Returned strings have static lifetime and are NUL-terminated.
std::string_view Find(std::string_view locale, std::string_view key);
std::string_view Text(std::string_view locale, std::string_view key);
std::string_view Text(std::string_view key);

}  // namespace rb_blitz::localization
