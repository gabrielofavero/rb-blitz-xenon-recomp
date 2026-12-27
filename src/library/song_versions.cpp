// SPDX-License-Identifier: GPL-2.0-only
#include "library/song_versions.h"

#include <algorithm>
#include <set>
#include <tuple>
#include <vector>

#include "library/song_management.h"

namespace rb_blitz::library {
namespace {

struct Range { char32_t first, last; };
struct Fold { char32_t source; std::u32string_view canonical; };
#include "song_version_unicode.inc"

template <size_t N>
bool InRanges(char32_t code, const Range (&ranges)[N]) {
  const auto it = std::ranges::lower_bound(ranges, code, {}, &Range::last);
  return it != std::end(ranges) && code >= it->first;
}

char32_t LowerAscii(char32_t code) {
  return code >= U'A' && code <= U'Z' ? code + (U'a' - U'A') : code;
}

std::u32string Decode(std::string_view value) {
  std::u32string result;
  result.reserve(value.size());
  for (size_t i = 0; i < value.size();) {
    const auto lead = static_cast<unsigned char>(value[i++]);
    if (lead < 0x80) {
      result.push_back(lead);
      continue;
    }
    // Legacy DTA may contain single-byte Latin-1 alongside UTF-8 metadata.
    const size_t tails = lead >= 0xf0 && lead <= 0xf4 ? 3 : lead >= 0xe0 && lead <= 0xef ? 2
                       : lead >= 0xc2 && lead <= 0xdf ? 1 : 0;
    auto code = static_cast<char32_t>(lead & (0x7f >> (tails + 1)));
    size_t seen = 0;
    while (seen < tails && i + seen < value.size()) {
      const auto next = static_cast<unsigned char>(value[i + seen]);
      if ((next & 0xc0) != 0x80) break;
      code = (code << 6) | (next & 0x3f);
      ++seen;
    }
    constexpr char32_t minimum[]{0, 0x80, 0x800, 0x10000};
    if (tails && seen == tails && code >= minimum[tails] && code <= 0x10ffff &&
        (code < 0xd800 || code > 0xdfff)) {
      result.push_back(code);
      i += tails;
    } else {
      result.push_back(lead == 0x96 ? U'\u2013' : lead == 0x97 ? U'\u2014' : lead);
    }
  }
  return result;
}

bool IsSpace(char32_t code) { return InRanges(code, kWhitespace); }
bool IsDash(char32_t code) { return code == U'-' || code == U'\u2013' || code == U'\u2014'; }
bool IsWord(char32_t code) { return code == U'_' || InRanges(code, kAlphanumeric); }

std::u32string Trim(std::u32string_view text, bool trim_dash = false) {
  const auto trim = [&](char32_t c) { return IsSpace(c) || (trim_dash && IsDash(c)); };
  while (!text.empty() && trim(text.front())) text.remove_prefix(1);
  while (!text.empty() && trim(text.back())) text.remove_suffix(1);
  return std::u32string(text);
}

std::u32string Canonical(std::u32string_view text, bool artist = false) {
  std::u32string result;
  for (char32_t code : text) {
    if (artist && code == U'&') result += U"and";
    else if (artist && code == U'+') result += U"plus";
    else if (code < 128) {
      if ((code >= U'0' && code <= U'9') || (LowerAscii(code) >= U'a' && LowerAscii(code) <= U'z'))
        result += LowerAscii(code);
    } else {
      const auto found = std::ranges::lower_bound(kFolds, code, {}, &Fold::source);
      if (found != std::end(kFolds) && found->source == code) result += found->canonical;
      else if (InRanges(code, kAlphanumeric)) result += code;
    }
  }
  return result;
}

size_t CreditStart(std::u32string_view lower, size_t start) {
  for (auto prefix : {U"featuring", U"feat", U"ft"}) {
    if (!lower.substr(start).starts_with(prefix)) continue;
    size_t offset = start + std::char_traits<char32_t>::length(prefix);
    if (offset == lower.size() || (lower[offset] != U'.' && !IsSpace(lower[offset]))) continue;
    if (lower[offset] == U'.') ++offset;
    while (offset < lower.size() && IsSpace(lower[offset])) ++offset;
    return offset;
  }
  return lower.size();
}

using Credits = std::set<std::u32string>;

std::u32string SplitCredits(std::u32string text, Credits& credits) {
  std::u32string lower = text;
  std::ranges::transform(lower, lower.begin(), LowerAscii);
  const auto collect = [&](size_t first, size_t credit, size_t end, size_t after) {
    auto name = Canonical(std::u32string_view(text).substr(credit, end - credit), true);
    if (!name.empty()) credits.insert(std::move(name));
    text.replace(first, after - first, 1, U' ');
    lower.replace(first, after - first, 1, U' ');
  };
  for (size_t pos = lower.find_first_of(U"[("); pos != lower.npos;
       pos = lower.find_first_of(U"[(", pos + 1)) {
    size_t word = pos + 1;
    while (word < lower.size() && IsSpace(lower[word])) ++word;
    const size_t credit = CreditStart(lower, word);
    const size_t end = lower.find_first_of(U"])", credit);
    if (end != lower.npos && end > credit) collect(pos, credit, end, end + 1);
  }
  for (size_t pos = 0; pos < lower.size(); ++pos) {
    if (lower[pos] != U'f' || (pos && IsWord(lower[pos - 1]))) continue;
    const size_t credit = CreditStart(lower, pos);
    if (credit == lower.size()) continue;
    const size_t end = std::min(lower.size(), lower.find_first_of(U"[(", credit));
    if (end > credit) collect(pos, credit, end, end);
  }
  return Trim(text, true);
}

std::vector<std::u32string> Numbers(std::u32string_view text, bool numbered_sections) {
  std::vector<std::u32string> result;
  const auto decimal = [](char32_t c) { return InRanges(c, kDecimal); };
  const auto roman = [](char32_t c) { return std::u32string_view(U"ivxlcdm").find(c) != std::u32string_view::npos; };
  for (size_t pos = 0; pos < text.size();) {
    if (!numbered_sections) {
      const size_t first = pos++;
      if (decimal(text[first])) {
        while (pos < text.size() && decimal(text[pos])) ++pos;
        result.emplace_back(text.substr(first, pos - first));
      }
      continue;
    }
    if (!IsWord(text[pos])) {
      ++pos;
      continue;
    }
    const size_t first = pos++;
    while (pos < text.size() && IsWord(text[pos])) ++pos;
    const auto word = text.substr(first, pos - first);
    constexpr std::u32string_view names[]{U"act", U"part", U"pt", U"chapter", U"volume",
        U"vol", U"disc", U"side", U"movement", U"episode", U"no"};
    if (std::ranges::find(names, word) == std::end(names)) continue;
    size_t start = pos;
    if (start < text.size() && text[start] == U'.' && (word == U"pt" || word == U"vol" || word == U"no"))
      ++start;
    if (start == text.size() || !IsSpace(text[start])) continue;
    while (start < text.size() && IsSpace(text[start])) ++start;
    size_t end = start;
    if (end < text.size() && decimal(text[end]))
      while (end < text.size() && decimal(text[end])) ++end;
    else
      while (end < text.size() && roman(text[end])) ++end;
    if (start != end && (end == text.size() || !IsWord(text[end]))) {
      result.emplace_back(text.substr(start, end - start));
      pos = end;
    }
  }
  return result;
}

bool Edition(std::u32string_view label) {
  constexpr std::u32string_view words[]{U"live", U"acoustic", U"demo", U"remix", U"edit", U"version",
      U"remaster", U"remastered", U"cover", U"instrumental", U"rerecord", U"rerecorded",
      U"rerecording", U"unplugged", U"karaoke", U"pedal", U"2x", U"rb1", U"rb2", U"rb3", U"rb4"};
  for (size_t pos = 0; pos < label.size();) {
    if (!IsWord(label[pos])) {
      ++pos;
      continue;
    }
    const size_t start = pos++;
    while (pos < label.size() && IsWord(label[pos])) ++pos;
    const auto word = label.substr(start, pos - start);
    if (std::ranges::find(words, word) != std::end(words)) return Numbers(label, true).empty();
    if (word == U"re" && pos + 1 < label.size() && (label[pos] == U'-' || label[pos] == U' ')) {
      for (std::u32string_view suffix : {U"recorded", U"recording", U"record"}) {
        const size_t end = pos + 1 + suffix.size();
        if (label.substr(pos + 1).starts_with(suffix) && (end == label.size() || !IsWord(label[end])))
          return Numbers(label, true).empty();
      }
    }
  }
  return false;
}

size_t EditionStart(std::u32string_view title) {
  if (title.size() < 4) return title.size();
  const auto last = title.back();
  if (last == U')' || last == U']') {
    const auto start = title.find_last_of(last == U')' ? U"()" : U"[]", title.size() - 2);
    if (start != title.npos && title[start] == (last == U')' ? U'(' : U'[') &&
        Edition(title.substr(start + 1, title.size() - start - 2))) return start;
    return title.size();
  }
  for (size_t i = title.size() - 1; i > 0; --i) {
    if (title[i] == U'(' || title[i] == U')' || title[i] == U'[' || title[i] == U']') break;
    if (i + 1 < title.size() && IsDash(title[i]) && IsSpace(title[i - 1]) && IsSpace(title[i + 1]))
      return Edition(title.substr(i + 2)) ? i - 1 : title.size();
  }
  return title.size();
}

struct Match {
  const Song* song;
  std::u32string title;
  std::u32string base;
  Credits credits;
  std::vector<std::u32string> editions;
  std::vector<std::u32string> numbers;
};

bool OneEditApart(std::u32string_view first, std::u32string_view second) {
  if (first.size() > second.size()) std::swap(first, second);
  if (second.size() - first.size() > 1) return false;
  const auto mismatch = std::ranges::mismatch(first, second);
  const size_t pos = mismatch.in1 - first.begin();
  if (second.size() != first.size()) return first.substr(pos) == second.substr(pos + 1);
  if (pos == first.size()) return false;
  if (first.substr(pos + 1) == second.substr(pos + 1)) return true;
  return pos + 1 < first.size() && first[pos] == second[pos + 1] && first[pos + 1] == second[pos] &&
         first.substr(pos + 2) == second.substr(pos + 2);
}

bool Duplicates(const Match& first, const Match& second) {
  if (!first.credits.empty() && !second.credits.empty() && first.credits != second.credits) return false;
  return first.title == second.title ||
      (first.base == second.base && (!first.editions.empty() || !second.editions.empty())) ||
      (first.editions == second.editions && std::min(first.title.size(), second.title.size()) >= 10 &&
       first.numbers == second.numbers && OneEditApart(first.title, second.title));
}

}  // namespace

SongVersionIndex IndexSongVersions(std::span<const Song* const> songs) {
  std::map<std::u32string, std::vector<Match>> artists;
  for (const Song* song : songs) {
    auto artist_text = Trim(Decode(song->artist));
    std::ranges::transform(artist_text, artist_text.begin(), LowerAscii);
    if (artist_text.empty() || artist_text == U"unknown artist" || artist_text == U"unknown" ||
        artist_text == U"n/a" || artist_text == U"none" || artist_text == U"-") continue;
    Match match{.song = song};
    auto artist = Canonical(SplitCredits(std::move(artist_text), match.credits), true);
    auto title = SplitCredits(Decode(song->title), match.credits);
    match.title = Canonical(title);
    if (artist.empty() || match.title.empty()) continue;
    std::ranges::transform(title, title.begin(), LowerAscii);
    match.numbers = Numbers(match.title, false);
    auto sections = Numbers(title, true);
    match.numbers.insert(match.numbers.end(), sections.begin(), sections.end());
    match.base = match.title;
    for (size_t start = EditionStart(title); start != title.size(); start = EditionStart(title)) {
      auto base = Trim(std::u32string_view(title).substr(0, start));
      auto normalized = Canonical(base);
      if (normalized.empty()) break;
      match.editions.push_back(Canonical(std::u32string_view(title).substr(start)));
      match.base = std::move(normalized);
      title = std::move(base);
    }
    artists[std::move(artist)].push_back(std::move(match));
  }

  SongVersionIndex index;
  size_t group_id = 0;
  for (auto& [artist, matches] : artists) {
    if (matches.size() < 2) continue;
    std::ranges::sort(matches, {}, [](const auto& match) {
      return std::tuple(match.editions.size(), match.credits.size(), match.title.size(),
                        std::string_view(match.song->title), std::string_view(match.song->identity));
    });
    std::vector<std::vector<const Match*>> groups;
    for (const auto& match : matches) {
      // A typo or a missing guest credit can connect otherwise distinct songs.
      // Require every version in a group to match every other version.
      const auto group = std::ranges::find_if(groups, [&](const auto& members) {
        return std::ranges::all_of(members, [&](auto* member) { return Duplicates(match, *member); });
      });
      if (group == groups.end()) groups.push_back({&match});
      else group->push_back(&match);
    }
    for (const auto& members : groups) {
      if (members.size() < 2) continue;
      ++group_id;
      for (size_t i = 0; i < members.size(); ++i)
        index.insert_or_assign(members[i]->song->identity, SongVersion{group_id, i});
    }
  }
  return index;
}

}  // namespace rb_blitz::library
