// SPDX-License-Identifier: GPL-2.0-only
#include "hooks/menu_music_metadata.h"

#include <algorithm>
#include <charconv>
#include <limits>
#include <string_view>
#include "ui/dtb_author.h"

namespace rb_blitz::shell_music {
namespace {
using ui::dtb::Node;

// songs.dta is an array of song records. Keep quoting/comments intact so display names,
// parentheses in strings and similarly named nested fields cannot become song keys.
class TextReader {
 public:
  explicit TextReader(std::string_view text) : text_(text) {
    if (text_.starts_with("\xEF\xBB\xBF")) text_.remove_prefix(3);
  }
  bool Read(std::vector<Node>* nodes) {
    while (Space() && pos_ < text_.size()) {
      Node node;
      if (!ReadNode(&node, 0)) return false;
      nodes->push_back(std::move(node));
    }
    return valid_;
  }

 private:
  bool Space() {
    while (pos_ < text_.size()) {
      const char c = text_[pos_];
      if (c == ' ' || c == '\t' || c == '\r' || c == '\n') { ++pos_; continue; }
      if (c == ';') {
        while (pos_ < text_.size() && text_[pos_] != '\n') ++pos_;
        continue;
      }
      if (text_.substr(pos_, 2) == "/*") {
        const auto end = text_.find("*/", pos_ + 2);
        if (end == std::string_view::npos) return valid_ = false;
        pos_ = end + 2;
        continue;
      }
      break;
    }
    return valid_;
  }
  bool ReadNode(Node* node, size_t depth) {
    if (!Space() || pos_ == text_.size() || depth > 64 || ++nodes_ > 200000) return false;
    const char first = text_[pos_++];
    if (first == '(') {
      *node = Node::Array({});
      while (Space() && pos_ < text_.size() && text_[pos_] != ')') {
        Node child;
        if (!ReadNode(&child, depth + 1)) return false;
        node->kids.push_back(std::move(child));
      }
      if (!valid_ || pos_ == text_.size()) return false;
      ++pos_;
      return true;
    }
    if (first == ')') return false;
    std::string value;
    if (first == '"' || first == '\'') {
      bool closed = false;
      while (pos_ < text_.size()) {
        char c = text_[pos_++];
        if (c == first) { closed = true; break; }
        if (c == '\\' && pos_ < text_.size() &&
            (text_[pos_] == first || text_[pos_] == '\\')) c = text_[pos_++];
        value += c;
      }
      if (!closed) return false;
    } else {
      value += first;
      while (pos_ < text_.size()) {
        const char c = text_[pos_];
        if (c == '(' || c == ')' || c == ';' || c == ' ' || c == '\t' || c == '\r' || c == '\n') break;
        value += c;
        ++pos_;
      }
    }
    *node = first == '"' ? Node::String(value) : Node::Symbol(value);
    return true;
  }
  std::string_view text_;
  size_t pos_ = 0;
  size_t nodes_ = 0;
  bool valid_ = true;
};

const Node* Field(const Node& record, std::string_view key) {
  for (const Node& child : record.kids) {
    if (child.tag == ui::dtb::kArray && child.kids.size() >= 2 && child.kids[0].text == key)
      return &child;
  }
  return nullptr;
}

int32_t SongId(const Node& record) {
  const Node* field = Field(record, "song_id");
  if (!field) return 0;
  const Node& value = field->kids[1];
  if (value.tag == ui::dtb::kInt) {
    return value.scalar <= static_cast<uint32_t>(std::numeric_limits<int32_t>::max())
        ? static_cast<int32_t>(value.scalar) : 0;
  }
  int32_t id = 0;
  const auto end = value.text.data() + value.text.size();
  const auto [next, error] = std::from_chars(value.text.data(), end, id);
  return error == std::errc{} && next == end && id > 0 ? id : 0;
}

// Older official DLC marks the song fake with this one comparison against the
// title's song version. Recognize the whole field so no other expression,
// variable, or extra argument can pass through the exception.
size_t LegacyFakeFieldSize(std::string_view text) {
  constexpr std::string_view tokens[] = {"(", "fake", "{", "==", "$SONG_VERSION", "0", "}", ")"};
  auto remaining = text;
  for (const auto token : tokens) {
    const auto whitespace = remaining.find_first_not_of(" \t\r\n");
    if (whitespace == std::string_view::npos) return 0;
    if ((token == "$SONG_VERSION" || token == "0") && whitespace == 0) return 0;
    remaining.remove_prefix(whitespace);
    if (!remaining.starts_with(token)) return 0;
    remaining.remove_prefix(token.size());
  }
  return text.size() - remaining.size();
}

// Consume complete tokens only. No expression from a rejected field is
// evaluated or copied into the replacement.
struct CompatibilityField {
  std::string_view text;
  size_t pos = 0;

  std::string_view Next() {
    pos = text.find_first_not_of(" \r\n\t", pos);
    if (pos == std::string_view::npos) {
      pos = text.size();
      return {};
    }
    const size_t start = pos++;
    if (text[start] == '\'') {
      const auto end = text.find('\'', pos);
      if (end == std::string_view::npos) return {};
      pos = end + 1;
    } else if (std::string_view("(){}").find(text[start]) == std::string_view::npos) {
      while (pos < text.size() && std::string_view(" \t\r\n(){}").find(text[pos]) ==
                                  std::string_view::npos) ++pos;
    }
    return text.substr(start, pos - start);
  }

  bool Take(std::string_view token) {
    const auto saved = pos;
    if (Next() == token) return true;
    pos = saved;
    return false;
  }

  bool Effect() {
    if (!Take("{") || !Take("do") || !Take("{") || !Take("$world") ||
        !Take("iterate") || !Take("PostProc") || !Take("$p")) return false;
    do {
      if (!Take("{") || !Take("$p") || !Take("set")) return false;
      const auto parameter = Next();
      if (parameter != "saturation" && parameter != "contrast" &&
          parameter != "hue" && parameter != "bloom_intensity") return false;
      auto value = Next();
      if (value.starts_with('-')) value.remove_prefix(1);
      if (value.empty() || value.size() > 12 || value == "." ||
          value.find('.') != value.rfind('.') ||
          value.find_first_not_of("0123456789.") != std::string_view::npos ||
          !Take("}")) return false;
    } while (!Take("}"));
    return Take("}");
  }

  bool Match(std::string& replacement) {
    if (Take("#ifndef")) {
      // Blitz has no real-guitar controller. Keep only the legacy format.
      if (!Take("kControllerRealGuitar") || !Take("(") || !Take("version") ||
          !Take("0") || !Take(")") || !Take("(") || !Take("format") || !Take("4") ||
          !Take(")") || !Take("#endif") || !Take("#ifdef") ||
          !Take("kControllerRealGuitar") || !Take("(") || !Take("version") ||
          !Take("30") || !Take(")") || !Take("(") || !Take("format") ||
          !Take("10") || !Take(")") || !Take("#endif")) return false;
      replacement = "(version 0) (format 4)";
      return true;
    }
    if (!Take("(")) return false;
    const auto key = Next();
    if (key == "downloaded" || key == "'downloaded'") {
      if (!Take("{") || !Take(">") || !Take("$SONG_VERSION") || !Take("0") ||
          !Take("}")) return false;
      replacement = "(downloaded TRUE)";
    } else if (key == "fake" || key == "'fake'") {
      if (!Take("{") || (!Take("'=='") && !Take("==")) || !Take("$SONG_VERSION") ||
          !Take("0") || !Take("}")) return false;
      replacement = "(fake FALSE)";
    } else if (key == "song_id" || key == "'song_id'") {
      auto id = Next();
      if (!id.ends_with('#') || id.size() < 2 || id.size() > 128) return false;
      id.remove_suffix(1);
      if (id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_")
          != std::string_view::npos) return false;
      replacement = "(song_id '" + std::string(id) + "#')";
    } else if (key == "game_origin" || key == "'game_origin'") {
      if (!Take("#ifdef") || !Take("CUSTOMSOURCE")) return false;
      const auto source = Next();
      if (!Take("#else")) return false;
      const auto fallback = Next();
      if (!Take("#endif") || !((source == "3rs" && fallback == "ugc_plus") ||
                                (source == "ugc_rv" && fallback == "rb3_dlc"))) return false;
      replacement = "(game_origin " + std::string(fallback) + ")";
    } else if (key == "context" || key == "'context'") {
      // Drop only the known optional post-processing recipe, never arbitrary commands.
      do {
        if (!Effect()) return false;
      } while (!Take(")"));
      replacement.clear();
      return true;
    } else {
      return false;
    }
    return Take(")");
  }
};

bool StaticText(std::string_view text, std::string* error, std::string* normalized = nullptr) {
  // Treat comments and quoted values as inert. Apart from the legacy fake
  // field, refuse scripting tokens. The structural parser checks the rest.
  for (size_t i = 0; i < text.size();) {
    const char c = text[i];
    if (c == ';') {
      while (i < text.size() && text[i] != '\n') ++i;
      continue;
    }
    if (text.substr(i, 2) == "/*") {
      const auto end = text.find("*/", i + 2);
      if (end == std::string_view::npos) {
        if (error) *error = "unterminated DTA comment at byte " + std::to_string(i);
        return false;
      }
      i = end + 2;
      continue;
    }
    if (c == '"' || c == '\'') {
      const char quote = c;
      bool closed = false;
      ++i;
      while (i < text.size()) {
        if (text[i] == '\\' && i + 1 < text.size() &&
            (text[i + 1] == quote || text[i + 1] == '\\')) { i += 2; continue; }
        if (text[i++] == quote) { closed = true; break; }
      }
      if (!closed) {
        if (error) *error = "unterminated DTA quote";
        return false;
      }
      continue;
    }
    if (normalized && (c == '(' || c == '#')) {
      CompatibilityField field{text.substr(i)};
      std::string replacement;
      if (field.Match(replacement) && replacement.size() <= field.pos) {
        replacement.resize(field.pos, ' ');
        normalized->replace(i, field.pos, replacement);
        i += field.pos;
        continue;
      }
    }
    if (c == '(') {
      if (const auto legacy_field = LegacyFakeFieldSize(text.substr(i))) {
        i += legacy_field;
        continue;
      }
    }
    if (c == '{' || c == '}' || c == '[' || c == ']' ||
        c == '$' || c == '#' || c == '@' || c == '\0' ||
        (static_cast<unsigned char>(c) < 0x20 && c != '\t' && c != '\r' && c != '\n')) {
      if (error) {
        *error = "unsupported DTA byte " + std::to_string(static_cast<unsigned char>(c)) +
                 " at offset " + std::to_string(i);
      }
      return false;
    }
    ++i;
  }
  return true;
}

bool StaticNodes(const std::vector<Node>& nodes) {
  for (const auto& node : nodes) {
    switch (node.tag) {
      case ui::dtb::kInt:
      case ui::dtb::kFloat:
      case ui::dtb::kSymbol:
      case ui::dtb::kString:
        break;
      case ui::dtb::kArray:
        if (!StaticNodes(node.kids)) return false;
        break;
      default:
        return false;
    }
  }
  return true;
}
}  // namespace

bool IsStaticSongMetadata(std::span<const uint8_t> bytes, bool compiled, std::string* error) {
  if (error) error->clear();
  if (bytes.empty() || bytes.size() > 2 * 1024 * 1024) {
    if (error) *error = "empty or oversized song metadata";
    return false;
  }
  std::vector<Node> nodes;
  if (compiled) {
    ui::dtb::RootHeader header;
    if (!ui::dtb::Parse(bytes.data(), bytes.size(), &nodes, &header, error)) return false;
  } else {
    const auto text = std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    if (!StaticText(text, error)) return false;
    if (!TextReader(text).Read(&nodes)) {
      if (error) *error = "malformed or over-limit text DTA";
      return false;
    }
  }
  if (!StaticNodes(nodes)) {
    if (error) *error = "executable nodes in song metadata";
    return false;
  }
  return true;
}

bool NormalizeSongDta(std::vector<uint8_t>& bytes, std::string* error) {
  if (bytes.empty() || bytes.size() > 2 * 1024 * 1024) return false;
  const std::string_view original(reinterpret_cast<const char*>(bytes.data()), bytes.size());
  std::string copy(original);
  if (!StaticText(original, error, &copy) || copy == original) return false;
  const std::span normalized(reinterpret_cast<const uint8_t*>(copy.data()), copy.size());
  if (!IsStaticSongMetadata(normalized, false, error)) return false;
  std::copy(normalized.begin(), normalized.end(), bytes.begin());
  return true;
}

std::vector<SongMetadata> ReadSongMetadata(std::span<const uint8_t> bytes, bool compiled,
                                         std::string* error) {
  if (error) error->clear();
  std::vector<Node> records;
  ui::dtb::RootHeader header;
  if (bytes.empty() || bytes.size() > 2 * 1024 * 1024 ||
      !(compiled ? ui::dtb::Parse(bytes.data(), bytes.size(), &records, &header, error)
                 : TextReader(std::string_view(reinterpret_cast<const char*>(bytes.data()),
                                               bytes.size())).Read(&records))) {
    if (error && error->empty()) *error = "invalid or oversized song metadata";
    return {};
  }
  // A song record is `(<key> (song (name ...) (title ...) (artist ...)))`. Two packagings exist and
  // both are real: a `songs.dta` that is the list itself (the shape the first cut was written for),
  // and one that wraps the list in a `(songs ...)` node - which is what a Rock Band 3 CON carries,
  // and whose wrapped form made the store's Downloaded matcher read "0 song(s) across 1 package"
  // for a package that does declare a song (measured 2026-10-21, boot
  // `out/_swap/store-probe/20261021-220415`; the parse succeeded, so no error was reported).
  std::vector<const Node*> candidates;
  std::vector<const Node*> pending;
  for (const Node& record : records) pending.push_back(&record);
  while (!pending.empty()) {
    const Node* node = pending.back();
    pending.pop_back();
    if (node->tag != ui::dtb::kArray || node->kids.empty()) continue;
    const Node* song = Field(*node, "song");
    if (song != nullptr) {
      candidates.push_back(node);
      continue;
    }
    // Not a song record: descend once into a wrapper's children (`songs`, or a nested list).
    for (const Node& child : node->kids) {
      if (child.tag == ui::dtb::kArray) pending.push_back(&child);
    }
  }
  std::vector<SongMetadata> songs;
  for (const Node* record : candidates) {
    const Node* song = Field(*record, "song");
    const Node* name = song != nullptr ? Field(*song, "name") : nullptr;
    if (song != nullptr && name != nullptr && name->kids.size() >= 2 && !name->kids[1].text.empty()) {
      SongMetadata entry;
      entry.key = record->kids[0].text;
      entry.stream = name->kids[1].text;
      entry.guest_id = SongId(*record);
      // The display identity the store matches on (§3.2). A record without them keeps empties,
      // which the matcher refuses rather than guessing.
      //
      // Two real placements exist and both are measured: the `song` node carries `title`/`artist`,
      // or the fields sit on the record beside it. A downloaded Rock Band 3 CON's `songs/songs.dta`
      // uses the second: `('o454039871_buildingamyster' ('name' "Building a Mystery")
      // ('artist' "Sarah McLachlan") ('song' ('name' "songs/o454.../o454...") ...))` - the `song`
      // node names only the stream. Reading the song node alone declared a song with empty fields,
      // which `LoadedSongIndex::Add` refuses, so the library still said 0 songs with no warning
      // (measured 2026-10-21, boot `out/_swap/store-probe/20261021-221242`). The record's `name` is
      // the display title in that shape, so it stands in for a missing `title`.
      if (const Node* title = Field(*song, "title")) entry.title = title->kids[1].text;
      else if (const Node* title = Field(*record, "title")) entry.title = title->kids[1].text;
      else if (const Node* title = Field(*record, "name")) entry.title = title->kids[1].text;
      if (const Node* artist = Field(*song, "artist")) entry.artist = artist->kids[1].text;
      else if (const Node* artist = Field(*record, "artist")) entry.artist = artist->kids[1].text;
      if (const Node* album = Field(*song, "album_name")) entry.album = album->kids[1].text;
      else if (const Node* album = Field(*record, "album_name")) entry.album = album->kids[1].text;
      songs.push_back(std::move(entry));
    }
  }
  return songs;
}

std::string StreamIdentity(std::string path) {
  for (char& c : path) {
    if (c == '\\') c = '/';
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  while (path.starts_with("./")) path.erase(0, 2);
  while (path.starts_with('/')) path.erase(0, 1);
  if (path.ends_with(".mogg")) path.resize(path.size() - 5);
  return path;
}

std::string SongKeyForStream(const std::vector<SongMetadata>& songs, const std::string& stream) {
  const std::string identity = StreamIdentity(stream);
  std::string key;
  for (const auto& song : songs) {
    if (StreamIdentity(song.stream) != identity) continue;
    if (!key.empty() && key != song.key) return {};  // ambiguous metadata must not pick another song
    key = song.key;
  }
  return key;
}
}  // namespace rb_blitz::shell_music
