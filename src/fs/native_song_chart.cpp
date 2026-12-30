// SPDX-License-Identifier: GPL-2.0-only
#include "fs/native_song_chart.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <fstream>
#include <locale>
#include <map>
#include <span>
#include <sstream>
#include <string_view>
#include <utility>

namespace rb_blitz::fs {
namespace {

using Bytes = std::vector<uint8_t>;
constexpr size_t kMaxChartBytes = 8 * 1024 * 1024;
constexpr size_t kMaxTrackCount = 256;
constexpr size_t kMaxEvents = 300000;
constexpr size_t kMaxTextEvents = 8192;
constexpr uint32_t kMaxTick = 0x0FFFFFFF;
constexpr std::array<std::string_view, 5> kParts = {
    "PART DRUMS", "PART BASS", "PART GUITAR", "PART VOCALS", "PART KEYS"};
constexpr std::array<std::string_view, 3> kHarmonies = {"HARM1", "HARM2", "HARM3"};
constexpr std::array<uint8_t, 4> kDifficulties = {60, 72, 84, 96};

struct Event {
  uint32_t tick;
  uint8_t status;
  uint8_t type;
  Bytes data;
};

struct Track {
  std::string name;
  std::vector<Event> events;
};

struct Song {
  uint16_t ppq = 0;
  int64_t offset_us = 0;
  Track tempo;
  std::vector<Track> tracks;
  std::vector<std::string> warnings;
};

struct Cursor {
  std::span<const uint8_t> bytes;
  size_t pos = 0;

  bool Take(size_t size, std::span<const uint8_t>& output) {
    if (size > bytes.size() - pos) return false;
    output = bytes.subspan(pos, size);
    pos += size;
    return true;
  }

  bool Var(uint32_t& value) {
    value = 0;
    for (int i = 0; i < 4 && pos < bytes.size(); ++i) {
      const uint8_t byte = bytes[pos++];
      value = (value << 7) | (byte & 127);
      if (byte < 128) return true;
    }
    return false;
  }
};

uint32_t BigEndian(std::span<const uint8_t> bytes) {
  uint32_t result = 0;
  for (const uint8_t byte : bytes) result = (result << 8) | byte;
  return result;
}

void BigEndian(Bytes& output, uint32_t value, int width) {
  for (int i = width - 1; i >= 0; --i) {
    output.push_back(static_cast<uint8_t>(value >> (i * 8)));
  }
}

void WriteVar(Bytes& bytes, uint32_t value) {
  int shift = 21;
  while (shift && (value >> shift) == 0) shift -= 7;
  while (shift) {
    bytes.push_back(static_cast<uint8_t>((value >> shift) & 127) | 128);
    shift -= 7;
  }
  bytes.push_back(static_cast<uint8_t>(value & 127));
}

bool Fail(std::string& error, std::string message) {
  error = std::move(message);
  return false;
}

Event Meta(uint32_t tick, uint8_t type, std::string_view value) {
  return Event{tick, 0xFF, type, Bytes(value.begin(), value.end())};
}

bool IsMeta(const Event& event, uint8_t type) {
  return event.status == 0xFF && event.type == type;
}

bool HasText(const Event& event, std::string_view value) {
  return IsMeta(event, 1) && std::ranges::equal(event.data, value);
}

bool IsNote(const Event& event) {
  return (event.status & 0xE0) == 0x80;
}

void AddNote(Track& track, uint32_t tick, uint32_t length, uint8_t pitch) {
  track.events.push_back(Event{tick, 0x90, 0, {pitch, 96}});
  track.events.push_back(Event{tick + length, 0x80, 0, {pitch, 0}});
}

void SortEvents(Track& track) {
  std::stable_sort(track.events.begin(), track.events.end(), [](const Event& left,
                                                               const Event& right) {
    return left.tick < right.tick;
  });
}

bool ReadSmfTrack(std::span<const uint8_t> bytes, Track& track, size_t& remaining_events,
                  std::string& error) {
  Cursor cursor{bytes};
  uint32_t tick = 0;
  uint8_t running = 0;
  bool ended = false;
  while (cursor.pos < bytes.size() && !ended) {
    uint32_t delta = 0;
    if (remaining_events == 0 || !cursor.Var(delta) || delta > kMaxTick - tick ||
        cursor.pos == bytes.size()) {
      return Fail(error, "invalid or excessive MIDI events");
    }
    --remaining_events;
    tick += delta;
    uint8_t status = bytes[cursor.pos];
    if (status >= 128) {
      ++cursor.pos;
      running = status < 0xF0 ? status : 0;
    } else {
      status = running;
    }
    Event event{tick, status, 0, {}};
    std::span<const uint8_t> data;
    if (status == 0xFF || status == 0xF0 || status == 0xF7) {
      if (status == 0xFF) {
        if (cursor.pos == bytes.size()) return Fail(error, "truncated MIDI meta event");
        event.type = bytes[cursor.pos++];
      }
      uint32_t size = 0;
      if (!cursor.Var(size) || !cursor.Take(size, data)) {
        return Fail(error, "truncated MIDI event payload");
      }
      if (IsMeta(event, 0x2F)) {
        if (size != 0) return Fail(error, "invalid MIDI end-of-track event");
        ended = true;
        continue;
      }
      if (IsMeta(event, 3)) {
        if (size > 127 || std::ranges::find(data, 0) != data.end()) {
          return Fail(error, "invalid MIDI track name");
        }
        const std::string_view name(reinterpret_cast<const char*>(data.data()), data.size());
        if (!name.empty() && !track.name.empty() && name != track.name) {
          return Fail(error, "conflicting MIDI track names");
        }
        if (!name.empty()) track.name = name;
        continue;
      }
    } else {
      const uint8_t kind = status >> 4;
      if (kind < 8 || kind > 14 || !cursor.Take(kind == 12 || kind == 13 ? 1 : 2, data) ||
          std::ranges::any_of(data, [](uint8_t byte) { return byte >= 128; })) {
        return Fail(error, "invalid MIDI channel event");
      }
    }
    event.data.assign(data.begin(), data.end());
    track.events.push_back(std::move(event));
  }
  if (!ended || cursor.pos != bytes.size()) return Fail(error, "invalid MIDI track ending");
  return true;
}

bool ReadSmf(std::span<const uint8_t> bytes, Song& song, std::string& error) {
  if (bytes.size() < 14 || !std::ranges::equal(bytes.first(4), std::string_view("MThd")) ||
      BigEndian(bytes.subspan(4, 4)) != 6 || BigEndian(bytes.subspan(8, 2)) != 1) {
    return Fail(error, "expected a format-1 Standard MIDI File");
  }
  const size_t count = BigEndian(bytes.subspan(10, 2));
  song.ppq = static_cast<uint16_t>(BigEndian(bytes.subspan(12, 2)));
  if (count < 2 || count > kMaxTrackCount || song.ppq == 0 || song.ppq >= 0x8000) {
    return Fail(error, "invalid MIDI track count or PPQ");
  }
  Cursor cursor{bytes.subspan(14)};
  size_t remaining_events = kMaxEvents;
  for (size_t i = 0; i < count; ++i) {
    std::span<const uint8_t> chunk;
    std::span<const uint8_t> track_bytes;
    if (!cursor.Take(8, chunk) || !std::ranges::equal(chunk.first(4), std::string_view("MTrk")) ||
        !cursor.Take(BigEndian(chunk.subspan(4)), track_bytes)) {
      return Fail(error, "invalid MIDI track chunk");
    }
    if (i == 0) {
      if (!ReadSmfTrack(track_bytes, song.tempo, remaining_events, error)) return false;
      song.tempo.name = "TEMPO TRACK";
      continue;
    }
    Track track;
    if (!ReadSmfTrack(track_bytes, track, remaining_events, error)) return false;
    if (std::ranges::any_of(track.events, [](const Event& event) {
          return IsMeta(event, 0x51) || IsMeta(event, 0x58);
        })) {
      return Fail(error, "MIDI timing events must be in the first track");
    }
    song.tracks.push_back(std::move(track));
  }
  if (cursor.pos != cursor.bytes.size()) return Fail(error, "trailing bytes after MIDI tracks");
  return true;
}

std::string_view Trim(std::string_view text) {
  constexpr std::string_view whitespace = " \t\r\n";
  const auto first = text.find_first_not_of(whitespace);
  if (first == std::string_view::npos) return {};
  return text.substr(first, text.find_last_not_of(whitespace) - first + 1);
}

std::string_view Word(std::string_view& line) {
  line = Trim(line);
  const auto end = line.find_first_of(" \t");
  const auto word = line.substr(0, end);
  line = end == std::string_view::npos ? std::string_view{} : Trim(line.substr(end));
  return word;
}

template <typename Number>
bool ParseNumber(std::string_view text, Number& result) {
  if (text.empty()) return false;
  const auto [end, status] = std::from_chars(text.data(), text.data() + text.size(), result);
  return status == std::errc{} && end == text.data() + text.size();
}

#if defined(__APPLE__)
bool ParseNumber(std::string_view text, double& result) {
  // Floating-point from_chars requires newer Apple deployment targets.
  if (text.empty() || text.front() == '+') return false;
  std::istringstream input{std::string(text)};
  input.imbue(std::locale::classic());
  input >> std::noskipws >> result;
  return input && input.eof();
}
#endif

bool ParseSyncEvent(std::string_view line, uint32_t tick, Track& track, std::string& error) {
  const auto event = Word(line);
  if (event == "A") {
    uint64_t anchor = 0;
    if (!ParseNumber(line, anchor)) return Fail(error, "invalid .chart tempo anchor");
    return true;
  }
  uint32_t value = 0;
  if (!ParseNumber(Word(line), value) || !value) return Fail(error, "invalid .chart timing event");
  if (event == "B") {
    const uint64_t tempo = (60000000000ULL + value / 2) / value;
    if (!tempo || tempo > 0xFFFFFF || !line.empty()) {
      return Fail(error, "unrepresentable .chart tempo");
    }
    Event result{tick, 0xFF, 0x51, {}};
    BigEndian(result.data, static_cast<uint32_t>(tempo), 3);
    track.events.push_back(std::move(result));
    return true;
  }
  if (event == "TS") {
    uint32_t denominator = 2;
    if (value > 255 || (!line.empty() && !ParseNumber(line, denominator)) || denominator > 7) {
      return Fail(error, "invalid .chart time signature");
    }
    track.events.push_back(Event{tick, 0xFF, 0x58,
                                {static_cast<uint8_t>(value),
                                 static_cast<uint8_t>(denominator), 24, 8}});
    return true;
  }
  return Fail(error, "unsupported .chart sync event");
}

bool ParseNoteEvent(std::string_view line, uint32_t tick, uint8_t difficulty, Track& track,
                    std::map<uint32_t, uint32_t>& phrases, bool drums, std::string& error) {
  const auto event = Word(line);
  uint32_t value = 0;
  uint32_t duration = 0;
  if (!ParseNumber(Word(line), value) || !ParseNumber(line, duration) ||
      std::max(1u, duration) > kMaxTick - tick) {
    return Fail(error, "invalid .chart instrument event");
  }
  if (event == "N" && value <= 4) {
    AddNote(track, tick, std::max(1u, duration), static_cast<uint8_t>(difficulty + value));
    return true;
  }
  if (event == "S" && value == 2 && duration) {
    // Rock Band shares the same phrase markers across difficulties.
    const auto [phrase, inserted] = phrases.emplace(tick, duration);
    if (!inserted && phrase->second != duration) {
      return Fail(error, "conflicting .chart overdrive phrases");
    }
    return true;
  }
  if (event == "N" && value >= 5) {
    // Blitz assigns buttons from the fret or pad, without these articulation markers.
    if (drums ? value >= 66 && value <= 68 : value == 5 || value == 6) return true;
    return Fail(error, drums ? "unsupported .chart drum pad or modifier" :
                               "unsupported .chart open or six-fret note");
  }
  return Fail(error, "unsupported .chart instrument event");
}

bool ParseGlobalEvent(std::string_view line, uint32_t tick, Track& track, std::string& error) {
  if (Word(line) != "E" || line.size() < 2 || line.front() != '"' || line.back() != '"') {
    return Fail(error, "invalid .chart global event");
  }
  line.remove_prefix(1);
  line.remove_suffix(1);
  if (line.starts_with("section ")) {
    if (line.find_first_of("[]\"") != std::string_view::npos || line.size() > 200) {
      return Fail(error, "invalid .chart section name");
    }
    track.events.push_back(Meta(tick, 1, "[" + std::string(line) + "]"));
  } else if (line == "music_start" || line == "music_end" || line == "end") {
    track.events.push_back(Meta(tick, 1, "[" + std::string(line) + "]"));
  } else if (line.starts_with("lyric ") || line == "phrase_start" || line == "phrase_end") {
    return Fail(error, "unsupported .chart vocal phrases");
  }
  return true;
}

bool ReadChart(std::string_view text, Song& song, std::string& error) {
  if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);
  if (text.find('\0') != std::string_view::npos) return Fail(error, "binary .chart data");
  enum class Section { kSong, kSync, kEvents, kPart, kUnsupported };
  Section section = Section::kUnsupported;
  std::vector<std::string_view> sections;
  constexpr size_t kDrums = 2;
  std::array<Track, 3> parts = {Track{"PART GUITAR", {}}, Track{"PART BASS", {}},
                                Track{"PART DRUMS", {}}};
  std::array<std::map<uint32_t, uint32_t>, parts.size()> phrases;
  Track events{"EVENTS", {}};
  size_t part = 0;
  uint8_t difficulty = 0;
  bool expecting_body = false;
  bool in_body = false;
  size_t line_count = 0;
  song.tempo.name = "TEMPO TRACK";

  while (!text.empty()) {
    const auto newline = text.find('\n');
    auto line = Trim(text.substr(0, newline));
    text = newline == std::string_view::npos ? std::string_view{} : text.substr(newline + 1);
    if (++line_count > kMaxEvents / 2) return Fail(error, "too many .chart lines");
    if (line.empty() || line.starts_with("//")) continue;
    if (expecting_body) {
      if (line != "{") return Fail(error, "missing .chart section opening");
      expecting_body = false;
      in_body = true;
      continue;
    }
    if (line == "}" && in_body) {
      in_body = false;
      continue;
    }
    if (!in_body) {
      if (line.size() < 3 || line.front() != '[' || line.back() != ']' ||
          sections.size() >= kMaxTrackCount) {
        return Fail(error, "invalid .chart section");
      }
      const auto name = line.substr(1, line.size() - 2);
      if (std::ranges::find(sections, name) != sections.end()) {
        return Fail(error, "duplicate .chart section");
      }
      sections.push_back(name);
      expecting_body = true;
      if (name == "Song") {
        section = Section::kSong;
      } else if (name == "SyncTrack") {
        section = Section::kSync;
      } else if (name == "Events") {
        section = Section::kEvents;
      } else {
        section = Section::kUnsupported;
        constexpr std::array<std::string_view, 4> names = {"Easy", "Medium", "Hard", "Expert"};
        for (size_t i = 0; i < names.size(); ++i) {
          if (!name.starts_with(names[i])) continue;
          const auto instrument = name.substr(names[i].size());
          if (instrument == "Single" || instrument == "DoubleBass" || instrument == "Drums") {
            section = Section::kPart;
            part = instrument == "Drums" ? kDrums : (instrument == "Single" ? 0 : 1);
            difficulty = kDifficulties[i];
          }
          break;
        }
        if (section == Section::kUnsupported) song.warnings.emplace_back("skipped " + std::string(name));
      }
      continue;
    }
    const auto equals = line.find('=');
    if (equals == std::string_view::npos) return Fail(error, "missing .chart event assignment");
    const auto key = Trim(line.substr(0, equals));
    const auto value = Trim(line.substr(equals + 1));
    if (section == Section::kSong) {
      if (key == "Resolution" && (!ParseNumber(value, song.ppq) || !song.ppq || song.ppq >= 0x8000)) {
        return Fail(error, "invalid .chart resolution");
      }
      if (key == "Offset") {
        double offset = 0;
        if (!ParseNumber(value, offset) || !std::isfinite(offset) || std::abs(offset) > 300) {
          return Fail(error, "invalid .chart offset");
        }
        song.offset_us = std::llround(offset * 1000000);
      }
    } else if (section != Section::kUnsupported) {
      uint32_t tick = 0;
      if (!ParseNumber(key, tick) || tick > kMaxTick) return Fail(error, "invalid .chart tick");
      if (section == Section::kSync && !ParseSyncEvent(value, tick, song.tempo, error)) return false;
      if (section == Section::kEvents && !ParseGlobalEvent(value, tick, events, error)) return false;
      if (section == Section::kPart &&
          !ParseNoteEvent(value, tick, difficulty, parts[part], phrases[part], part == kDrums, error)) {
        return false;
      }
    }
  }
  if (expecting_body || in_body || !song.ppq || song.tempo.events.empty()) {
    return Fail(error, "incomplete .chart song or sync track");
  }
  for (size_t i = 0; i < parts.size(); ++i) {
    uint32_t previous_end = 0;
    for (const auto& [start, length] : phrases[i]) {
      if (start < previous_end) return Fail(error, "overlapping .chart overdrive phrases");
      previous_end = start + length;
      AddNote(parts[i], start, length, 116);
    }
    song.tracks.push_back(std::move(parts[i]));
  }
  song.tracks.push_back(std::move(events));
  return true;
}

bool IsPlayable(size_t part, uint8_t note) {
  if (part == static_cast<size_t>(NativeSongPart::kVocals)) return note >= 36 && note <= 84;
  return std::ranges::any_of(kDifficulties, [note](uint8_t base) {
    return note >= base && note <= base + 4;
  });
}

struct Timing {
  uint16_t ppq;
  const Track& tempo;

  uint32_t TickAt(uint64_t elapsed_us, bool nearest = false) const {
    // Keep the remainder across tempo segments by measuring time in PPQ-scaled μs.
    uint64_t remaining = elapsed_us * ppq;
    uint32_t tick = 0;
    uint32_t us_per_beat = 500000;
    for (const auto& event : tempo.events) {
      if (!IsMeta(event, 0x51)) continue;
      const uint64_t duration = static_cast<uint64_t>(event.tick - tick) * us_per_beat;
      if (duration > remaining) break;
      remaining -= duration;
      tick = event.tick;
      us_per_beat = BigEndian(event.data);
    }
    if (nearest) remaining += us_per_beat / 2;
    return static_cast<uint32_t>(std::min<uint64_t>(kMaxTick, tick + remaining / us_per_beat));
  }
};

bool ApplyOffset(Song& song, std::string& error) {
  if (song.offset_us == 0) return true;
  const bool trim = song.offset_us < 0;
  const uint64_t distance = static_cast<uint64_t>(std::abs(song.offset_us));
  uint32_t tempo = 500000;
  for (const auto& event : song.tempo.events) {
    if (event.tick != 0) break;
    if (IsMeta(event, 0x51)) tempo = BigEndian(event.data);
  }
  const uint64_t shift = trim ? Timing{song.ppq, song.tempo}.TickAt(distance, true)
                              : (distance * song.ppq + tempo / 2) / tempo;
  if (shift == 0) return true;
  if (shift > kMaxTick) return Fail(error, "unrepresentable .chart offset");

  const auto translate = [&](Event& event) {
    if (trim) {
      if (event.tick < shift) return false;
      event.tick -= static_cast<uint32_t>(shift);
    } else {
      if (event.tick > kMaxTick - shift) return false;
      event.tick += static_cast<uint32_t>(shift);
    }
    return true;
  };
  for (auto& track : song.tracks) {
    for (auto& event : track.events) {
      if (!translate(event)) {
        return Fail(error, trim ? "chart offset puts authored events before audio time zero"
                                : "chart offset exceeds MIDI timeline");
      }
    }
  }
  std::array<std::optional<Event>, 2> timing_at_zero;
  for (const auto& event : song.tempo.events) {
    if (event.tick > (trim ? shift : 0)) break;
    timing_at_zero[IsMeta(event, 0x51) ? 0 : 1] = event;
  }
  if (trim) {
    std::erase_if(song.tempo.events, [&](const Event& event) { return event.tick <= shift; });
  }
  for (auto& event : song.tempo.events) {
    if (!translate(event)) return Fail(error, "chart offset exceeds MIDI timing range");
  }
  for (auto& event : timing_at_zero) {
    if (event) {
      event->tick = 0;
      song.tempo.events.push_back(std::move(*event));
    }
  }
  SortEvents(song.tempo);
  return true;
}

bool BuildBeat(const Timing& timing, uint32_t end_tick, Track& beat, std::string& error) {
  std::vector<std::array<uint32_t, 3>> signatures{{0, 4, 2}};
  for (const auto& event : timing.tempo.events) {
    if (IsMeta(event, 0x58)) {
      if (event.tick == signatures.back()[0]) signatures.pop_back();
      signatures.push_back({event.tick, event.data[0], event.data[1]});
    }
  }
  for (size_t i = 0; i < signatures.size(); ++i) {
    const auto [start, numerator, power] = signatures[i];
    const uint32_t stop = i + 1 < signatures.size() ? signatures[i + 1][0] : end_tick;
    const uint32_t interval = timing.ppq * 4;
    const uint32_t denominator = 1u << power;
    if (interval < denominator) return Fail(error, "MIDI PPQ cannot represent a beat");
    for (uint64_t index = 0; ; ++index) {
      const uint64_t tick = start + (index * interval + denominator / 2) / denominator;
      if (tick >= stop || tick >= end_tick) break;
      if (beat.events.size() >= kMaxEvents / 2) return Fail(error, "excessive MIDI beat span");
      const auto length = std::min<uint32_t>(std::max(1u, interval / (denominator * 4)),
                                             end_tick - static_cast<uint32_t>(tick));
      AddNote(beat, static_cast<uint32_t>(tick), length, index % numerator == 0 ? 12 : 13);
    }
  }
  return true;
}

bool NormalizeTrack(Track& track, size_t part, NativeSongChart& result, std::string& error) {
  size_t text_events = 0;
  bool playable = false;
  std::array<bool, 4> drum_mixes{};
  for (auto& event : track.events) {
    if (event.status == 0xF0 || event.status == 0xF7) {
      return Fail(error, "unsupported system-exclusive events in " + track.name);
    }
    if (event.status == 0xFF && (event.type == 1 || event.type == 5)) {
      if (++text_events > kMaxTextEvents || event.data.size() > 511 ||
          std::ranges::find(event.data, 0) != event.data.end()) {
        return Fail(error, "unsafe MIDI text in " + track.name);
      }
      constexpr std::string_view mix_prefix = "[mix ";
      if (part == static_cast<size_t>(NativeSongPart::kDrums) &&
          event.data.size() >= 14 &&
          std::ranges::equal(std::span(event.data).first(mix_prefix.size()), mix_prefix) &&
          event.data[5] >= '0' && event.data[5] <= '3' && event.data[6] == ' ') {
        drum_mixes[event.data[5] - '0'] = true;
        // All drum lanes share the backing mix. Layer selections must agree with DTA.
        const auto mix = "[mix " + std::to_string(event.data[5] - '0') + " drums0]";
        event = Meta(event.tick, 1, mix);
      }
    }
    if (IsNote(event) && (event.status & 0xF0) == 0x90 && event.data[1] &&
        part < kParts.size() && IsPlayable(part, event.data[0])) {
      playable = true;
    }
  }
  std::erase_if(track.events, [](const Event& event) {
    return !IsNote(event) && !IsMeta(event, 1) && !IsMeta(event, 5);
  });
  if (part < kParts.size()) result.parts[part] = playable;
  if (playable && part == static_cast<size_t>(NativeSongPart::kDrums)) {
    for (size_t i = 0; i < drum_mixes.size(); ++i) {
      if (!drum_mixes[i]) track.events.push_back(Meta(0, 1, "[mix " + std::to_string(i) + " drums0]"));
    }
  }
  return true;
}

void WriteTrack(Bytes& midi, Track& track) {
  SortEvents(track);
  Bytes buffer;
  buffer.reserve(track.events.size() * 4);
  const auto name = Meta(0, 3, track.name);
  buffer.insert(buffer.end(), {0, 0xFF, 3});
  WriteVar(buffer, static_cast<uint32_t>(name.data.size()));
  buffer.insert(buffer.end(), name.data.begin(), name.data.end());
  uint32_t last_tick = 0;
  for (const auto& event : track.events) {
    WriteVar(buffer, event.tick - last_tick);
    last_tick = event.tick;
    buffer.push_back(event.status);
    if (event.status == 0xFF) {
      buffer.push_back(event.type);
      WriteVar(buffer, static_cast<uint32_t>(event.data.size()));
    }
    buffer.insert(buffer.end(), event.data.begin(), event.data.end());
  }
  buffer.insert(buffer.end(), {0, 0xFF, 0x2F, 0});
  midi.insert(midi.end(), {'M', 'T', 'r', 'k'});
  BigEndian(midi, static_cast<uint32_t>(buffer.size()), 4);
  midi.insert(midi.end(), buffer.begin(), buffer.end());
}

bool Normalize(Song song, uint32_t audio_duration, NativeSongChart& result, std::string& error) {
  const size_t vocals = static_cast<size_t>(NativeSongPart::kVocals);
  constexpr uint32_t guest_ppq = 480;
  if (song.ppq != guest_ppq) {
    // Blitz requires 480 PPQ. Scale absolute positions so rounding cannot accumulate.
    const auto rescale = [source_ppq = song.ppq](Track& track) {
      for (auto& event : track.events) {
        const uint64_t tick = (uint64_t{event.tick} * guest_ppq + source_ppq / 2) / source_ppq;
        if (tick > kMaxTick) return false;
        event.tick = static_cast<uint32_t>(tick);
      }
      return true;
    };
    if (!rescale(song.tempo) || !std::ranges::all_of(song.tracks, rescale)) {
      return Fail(error, "chart positions exceed the guest MIDI resolution limit");
    }
    song.ppq = guest_ppq;
  }
  std::erase_if(song.tempo.events, [](const Event& event) {
    return !IsMeta(event, 0x51) && !IsMeta(event, 0x58);
  });
  for (const auto& event : song.tempo.events) {
    if (IsMeta(event, 0x51) ? event.data.size() != 3 || !BigEndian(event.data)
                            : event.data.size() != 4 || !event.data[0] || event.data[1] > 7) {
      return Fail(error, "invalid MIDI tempo or time signature");
    }
  }
  SortEvents(song.tempo);
  if (!ApplyOffset(song, error)) return false;
  Timing timing{song.ppq, song.tempo};

  std::array<std::optional<Track>, kParts.size() + kHarmonies.size() + 2> tracks;
  constexpr size_t events_index = kParts.size() + kHarmonies.size();
  constexpr size_t beat_index = events_index + 1;
  uint32_t last_gem = 0;
  uint32_t first_gem = kMaxTick;
  result.warnings = std::move(song.warnings);
  for (auto& track : song.tracks) {
    const auto named_part = std::ranges::find(kParts, track.name);
    const auto harmony = std::ranges::find(kHarmonies, track.name);
    size_t index;
    if (named_part != kParts.end()) {
      index = static_cast<size_t>(named_part - kParts.begin());
    } else if (harmony != kHarmonies.end()) {
      index = kParts.size() + static_cast<size_t>(harmony - kHarmonies.begin());
    } else if (track.name == "EVENTS") {
      index = events_index;
    } else if (track.name == "BEAT") {
      index = beat_index;
    } else {
      if (!track.name.empty()) result.warnings.push_back("skipped " + track.name);
      continue;
    }
    if (tracks[index]) return Fail(error, "duplicate MIDI track " + track.name);
    if (!NormalizeTrack(track, index, result, error)) return false;
    if (index < kParts.size()) {
      for (const auto& event : track.events) {
        if (!IsNote(event) || !IsPlayable(index, event.data[0])) continue;
        last_gem = std::max(last_gem, event.tick);
        if ((event.status & 0xF0) == 0x90 && event.data[1]) {
          first_gem = std::min(first_gem, event.tick);
        }
      }
    }
    tracks[index] = std::move(track);
  }
  if (!std::ranges::any_of(result.parts, [](bool authored) { return authored; })) {
    return Fail(error, "no supported note-bearing MIDI tracks");
  }
  for (size_t i = 0; i < kParts.size(); ++i) {
    if (!result.parts[i]) tracks[i].reset();
  }
  if (result.parts[vocals]) result.vocal_parts = 1;
  for (size_t i = 0; i < kHarmonies.size(); ++i) {
    if (!result.parts[vocals]) tracks[kParts.size() + i].reset();
    if (tracks[kParts.size() + i]) result.vocal_parts = static_cast<unsigned>(i + 1);
  }

  if (!tracks[events_index]) tracks[events_index] = Track{"EVENTS", {}};
  auto& events = *tracks[events_index];
  const auto authored_end = std::ranges::find_if(events.events, [](const Event& event) {
    return HasText(event, "[end]");
  });
  // An early export marker can precede the last note-off. Use the same
  // bounded ending as a chart without an authored end and emit it only once.
  const bool has_end = authored_end != events.events.end() && authored_end->tick > last_gem;
  if (!has_end && authored_end != events.events.end()) {
    std::erase_if(events.events, [](const Event& event) { return HasText(event, "[end]"); });
  }
  if (last_gem > kMaxTick - 2 * song.ppq) return Fail(error, "unrepresentable MIDI end time");
  const uint32_t end_tick = has_end
                              ? authored_end->tick
                              : std::max(last_gem + 2 * song.ppq,
                                         timing.TickAt(static_cast<uint64_t>(audio_duration) * 1000));
  if (std::ranges::none_of(events.events, [](const Event& event) {
        return HasText(event, "[music_start]");
      })) {
    events.events.push_back(Meta(first_gem > song.ppq ? first_gem - song.ppq : 0, 1, "[music_start]"));
  }
  if (std::ranges::none_of(events.events, [](const Event& event) {
        return HasText(event, "[music_end]");
      })) {
    events.events.push_back(Meta(std::max(last_gem, end_tick > song.ppq ? end_tick - song.ppq : 0),
                                 1, "[music_end]"));
  }
  if (!has_end) events.events.push_back(Meta(end_tick, 1, "[end]"));
  // The guest uses a native practice marker to build its section-type table.
  if (std::ranges::none_of(events.events, [](const Event& event) {
        if (!IsMeta(event, 1) || event.data.empty()) return false;
        const std::string_view text(reinterpret_cast<const char*>(event.data.data()),
                                    event.data.size());
        return text.starts_with("[prc_");
      })) {
    events.events.push_back(Meta(0, 1, "[prc_verse_1]"));
  }
  if (!tracks[beat_index] || tracks[beat_index]->events.empty()) {
    tracks[beat_index] = Track{"BEAT", {}};
    if (!BuildBeat(timing, end_tick, *tracks[beat_index], error)) return false;
  }

  const auto count = std::ranges::count_if(tracks, [](const auto& track) { return bool(track); });
  result.midi = {'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 1};
  BigEndian(result.midi, static_cast<uint32_t>(count + 2), 2);
  BigEndian(result.midi, song.ppq, 2);
  WriteTrack(result.midi, song.tempo);
  for (auto& track : tracks) {
    if (track) WriteTrack(result.midi, *track);
  }
  // The guest converts sections to lighting when it sees no lighting cues.
  // Supply a neutral cue so source charts need no authored venue or MILO.
  Track venue{"VENUE", {Meta(0, 1, "[lighting (loop_warm)]")}};
  WriteTrack(result.midi, venue);
  return true;
}

std::optional<NativeSongChart> PrepareChart(std::span<const uint8_t> bytes, bool is_chart,
                                            std::string& error, uint32_t audio_duration_ms,
                                            int32_t delay_ms) {
  Song song;
  if (is_chart) {
    if (!ReadChart({reinterpret_cast<const char*>(bytes.data()), bytes.size()}, song, error)) {
      return std::nullopt;
    }
  } else if (!ReadSmf(bytes, song, error)) {
    return std::nullopt;
  }
  song.offset_us += static_cast<int64_t>(delay_ms) * 1000;
  if (std::abs(song.offset_us) > 300000000) {
    Fail(error, "combined chart delay exceeds supported range");
    return std::nullopt;
  }
  NativeSongChart result;
  if (!Normalize(std::move(song), audio_duration_ms, result, error)) return std::nullopt;
  return result;
}

}  // namespace

std::optional<NativeSongChart> ReadNativeSongChart(const std::filesystem::path& path,
                                                  std::string& error,
                                                  uint32_t audio_duration_ms,
                                                  int32_t delay_ms) {
  error.clear();
  std::ifstream input(path, std::ios::binary | std::ios::ate);
  const auto size = input.tellg();
  if (size <= 0 || size > static_cast<std::streamoff>(kMaxChartBytes)) {
    Fail(error, "unreadable or oversized song chart");
    return std::nullopt;
  }
  Bytes bytes(static_cast<size_t>(size));
  input.seekg(0);
  if (!input.read(reinterpret_cast<char*>(bytes.data()), size)) {
    Fail(error, "could not read complete song chart");
    return std::nullopt;
  }
  std::string extension = path.extension().string();
  for (auto& c : extension) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  return PrepareChart(bytes, extension == ".chart", error, audio_duration_ms, delay_ms);
}

std::optional<NativeSongChart> ReadNativeSongMidi(std::span<const uint8_t> midi,
                                                 std::string& error,
                                                 uint32_t audio_duration_ms) {
  error.clear();
  if (midi.empty() || midi.size() > kMaxChartBytes) {
    Fail(error, "unreadable or oversized song MIDI");
    return std::nullopt;
  }
  return PrepareChart(midi, false, error, audio_duration_ms, 0);
}

}  // namespace rb_blitz::fs
