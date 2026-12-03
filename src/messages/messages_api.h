// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <cstddef>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace rb_blitz::messages {

inline constexpr std::string_view kFeedUrl =
    "https://gabrielofavero.github.io/rb-blitz-xenon-recomp/feed.json";
inline constexpr std::size_t kMaxMessageBodyCharacters = 1024;

struct MessageTranslation {
  std::string title;
  std::string body;
  std::string notification;
};

struct Message {
  std::string id;
  std::string title;
  std::string body;
  std::string published;
  std::string icon = "icon_misc";
  std::string notification;
  std::map<std::string, MessageTranslation, std::less<>> translations;
};

struct MessageFeed {
  int schema_version = 1;
  std::string latest_version;
  std::string generated_at;
  std::vector<Message> messages;
  std::vector<std::string> warnings;
};

enum class VersionStatus { kCurrent, kUpdateAvailable, kLocalNewer, kMalformed };

// Structural failures reject the source. Bad individual messages are dropped; a bad version or
// timestamp leaves the messages usable and is reported through warnings.
bool ParseFeed(std::string_view body, MessageFeed* feed, std::string* error);
Message LocalizeMessage(const Message& message, std::string_view locale);
VersionStatus CompareVersions(std::string_view current, std::string_view latest);
std::string_view VersionStatusToken(VersionStatus status);
// The production URL is exact. Only a diagnostic override may use loopback HTTP.
bool IsAllowedFeedUrl(std::string_view url, bool diagnostic_override);

}  // namespace rb_blitz::messages
