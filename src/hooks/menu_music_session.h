// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include "hooks/menu_music_pool.h"
#include <map>
#include <utility>

namespace rb_blitz::shell_music {

// Stable metadata identities and a single ordered playback history. Mounts are
// deliberately external: evicting a device never invalidates a song or cursor.
class MusicSession {
 public:
  static constexpr size_t kAhead = 3;
  static constexpr size_t kBehind = 2;
  static constexpr size_t kResidentLimit = 8;
  enum class Outcome { kQueued, kHeard, kSkipped, kFailed };
  struct Entry { size_t song; size_t pass; Outcome outcome = Outcome::kQueued; };

  size_t Discover(size_t package, std::vector<PoolEntry> songs) {
    if (PackageRetired(package) || !discovered_.insert(package).second) return 0;
    const size_t before = sources_.size();
    for (auto& song : songs) {
      const auto identity = SongIdentity(PoolSongKey(song));
      if (identity.empty() || identities_.contains(identity)) continue;
      const size_t id = sources_.size();
      identities_.emplace(identity, id);
      sources_.push_back(std::move(song));
      packages_.push_back(package);
      strikes_.push_back(0);
      hidden_.push_back(false);
      remaining_.push_back(id);
    }
    return sources_.size() - before;
  }

  // Adopt the native title track at the first Load; subsequent moves use this
  // same history/cursor, including forward traversal after Previous.
  bool AdoptFirst(size_t song) {
    if (!playlist_.empty() || !Usable(song)) return false;
    playlist_.push_back({song, pass_});
    std::erase(remaining_, song);
    cursor_ = 0;
    return true;
  }

  void DiscoveryComplete() { discovery_complete_ = true; }
  // A full catalog makes both the opener and every later draw uniform by song,
  // including merged packs. Readiness and discovery order cannot choose a track.
  void RequireCompleteDiscovery() { require_complete_discovery_ = true; }
  // A cold catalog can open with a randomly probed package. Reserve only its
  // first song; the full catalog will plan the following songs once ready.
  bool PlanOpeningFromPackage(size_t package, std::mt19937& rng) {
    if (!playlist_.empty()) return false;
    std::vector<size_t> candidates;
    for (size_t id = 0; id < sources_.size(); ++id)
      if (packages_[id] == package && Usable(id)) candidates.push_back(id);
    if (candidates.empty()) return false;
    const auto song = candidates[std::uniform_int_distribution<size_t>(0, candidates.size()-1)(rng)];
    playlist_.push_back({song, pass_});
    std::erase(remaining_, song);
    return true;
  }
  // During a cold catalog build, reserve one new song from the next randomly
  // probed package. This keeps Next usable before the complete index is ready.
  // A native-only import can offer its first ready song immediately after the
  // current bundled track, ahead of the queued bundled rotation.
  bool PlanSuccessorFromPackage(size_t package, std::mt19937& rng, bool play_next = false) {
    if (playlist_.empty()) return false;
    std::vector<size_t> candidates;
    for (size_t id = 0; id < sources_.size(); ++id) {
      if (packages_[id] != package || !Usable(id)) continue;
      if (std::any_of(playlist_.begin(), playlist_.end(),
                      [id](const Entry& entry) { return entry.song == id; })) continue;
      candidates.push_back(id);
    }
    if (candidates.empty()) return false;
    const auto song = candidates[std::uniform_int_distribution<size_t>(0, candidates.size()-1)(rng)];
    const auto position = cursor_ == kNoIndex ? 0 : cursor_ + 1;
    if (play_next) playlist_.insert(playlist_.begin() + position, {song, pass_});
    else playlist_.push_back({song, pass_});
    std::erase(remaining_, song);
    return true;
  }
  bool DiscoveryFinished() const { return discovery_complete_; }
  void BlockPackage(size_t package) { blocked_.insert(package); }
  bool PackageRetired(size_t package) const { return retired_.contains(package); }
  bool PackageBlocked(size_t package) const {
    return blocked_.contains(package) || PackageRetired(package);
  }
  bool Hidden(size_t song) const { return song < hidden_.size() && hidden_[song]; }
  void SetHidden(size_t song, bool hidden) {
    if (song >= hidden_.size() || hidden_[song] == hidden) return;
    hidden_[song] = hidden;
    if (hidden) {
      std::erase(remaining_, song);
    } else if (std::none_of(playlist_.begin(), playlist_.end(), [&](const Entry& entry) {
                 const bool upcoming = cursor_ == kNoIndex || &entry > &playlist_[cursor_];
                 return entry.pass == pass_ && entry.song == song &&
                        (upcoming || entry.outcome == Outcome::kHeard);
               })) {
      remaining_.push_back(song);
    }
  }
  void RetirePackages(const std::set<size_t>& packages) {
    if (packages.empty()) return;
    retired_.insert(packages.begin(), packages.end());
    // Song IDs and history positions stay valid for the open stream. Releasing
    // the key lets the replacement generation publish the same guest song ID.
    std::erase_if(identities_, [&](const auto& entry) {
      return packages.contains(Package(entry.second));
    });
    std::erase_if(remaining_, [&](size_t song) { return packages.contains(Package(song)); });
  }
  bool Usable(size_t song) const {
    return song < sources_.size() && strikes_[song] < 3 && !hidden_[song] &&
           !PackageBlocked(packages_[song]);
  }
  size_t UpcomingCount() const {
    size_t count = 0;
    for (size_t i = cursor_ == kNoIndex ? 0 : cursor_ + 1; i < playlist_.size(); ++i)
      if (Usable(playlist_[i].song)) ++count;
    return count;
  }
  bool NeedsDiscovery() const {
    return !discovery_complete_ && UpcomingCount() < (cursor_ == kNoIndex ? 1 + kAhead : kAhead);
  }

  // Reserve only the current/initial entry plus a few successors. A merged pack
  // can contribute many cheap catalog records without mounting other packages.
  void PlanAhead(std::mt19937& rng) {
    if (require_complete_discovery_ && !discovery_complete_) return;
    size_t ahead = UpcomingCount();
    const size_t wanted = cursor_ == kNoIndex ? 1 + kAhead : kAhead;
    while (ahead < wanted) {
      if (remaining_.empty()) {
        if (!discovery_complete_) break;  // never repeat ahead of unseen packages
        for (size_t id = 0; id < sources_.size(); ++id)
          if (Usable(id)) remaining_.push_back(id);
        if (remaining_.empty()) break;
        ++pass_;
      }
      if (remaining_.size() == 1 && !playlist_.empty() && remaining_[0] == playlist_.back().song)
        break;  // sole song must not follow itself
      // Incremental Fisher-Yates: an O(1) uniform draw and removal. A rejected
      // immediate repeat stays in the deck; failed entries are removed lazily.
      const size_t pick = std::uniform_int_distribution<size_t>(0, remaining_.size()-1)(rng);
      const auto song = remaining_[pick];
      if (!playlist_.empty() && song == playlist_.back().song) continue;
      remaining_[pick] = remaining_.back();
      remaining_.pop_back();
      if (!Usable(song)) continue;
      playlist_.push_back({song, pass_});
      ++ahead;
    }
  }

  size_t NextPosition() const { return FindUsablePosition(cursor_ == kNoIndex ? 0 : cursor_ + 1); }
  size_t FindUsablePosition(size_t begin) const {
    for (size_t i = begin; i < playlist_.size(); ++i)
      if (Usable(playlist_[i].song)) return i;
    return kNoIndex;
  }
  bool Select(size_t position) {
    if (position >= playlist_.size() || !Usable(playlist_[position].song)) return false;
    cursor_ = position;
    return true;
  }
  // Future navigator seam: >=5 s restarts; otherwise follow actual history.
  // No commands, input interception or guest navigation are installed here.
  size_t PreviousPosition(uint32_t samples) const {
    if (cursor_ == kNoIndex || samples >= 5 * 44100) return cursor_;
    for (size_t i = cursor_; i > 0; --i)
      if (Usable(playlist_[i-1].song)) return i-1;
    return cursor_;
  }
  void Heard(size_t song) {
    if (song >= sources_.size()) return;
    strikes_[song] = 0;
    heard_.insert(song);
    if (cursor_ != kNoIndex && playlist_[cursor_].song == song)
      playlist_[cursor_].outcome = Outcome::kHeard;
  }
  void Failed(size_t song) {
    if (song >= sources_.size()) return;
    ++strikes_[song];
    if (cursor_ != kNoIndex && playlist_[cursor_].song == song)
      playlist_[cursor_].outcome = Outcome::kFailed;
  }
  void Skipped() {
    if (cursor_ != kNoIndex && playlist_[cursor_].outcome == Outcome::kQueued)
      playlist_[cursor_].outcome = Outcome::kSkipped;
  }

  std::set<size_t> WarmPackages(const std::vector<size_t>& pins = {}) const {
    std::set<size_t> result;
    if (cursor_ != kNoIndex) {
      result.insert(packages_[playlist_[cursor_].song]);
      size_t kept = 0;
      for (size_t i = cursor_; i > 0 && kept < kBehind; --i)
        if (Usable(playlist_[i-1].song)) { result.insert(packages_[playlist_[i-1].song]); ++kept; }
    }
    size_t kept = 0;
    const size_t wanted = cursor_ == kNoIndex ? 1 + kAhead : kAhead;
    for (size_t i = cursor_ == kNoIndex ? 0 : cursor_ + 1;
         i < playlist_.size() && kept < wanted; ++i)
      if (Usable(playlist_[i].song)) { result.insert(packages_[playlist_[i].song]); ++kept; }
    for (size_t id : pins) if (id < packages_.size()) result.insert(packages_[id]);
    return result;
  }
  size_t Cursor() const { return cursor_; }
  size_t SongAt(size_t position) const { return playlist_.at(position).song; }
  size_t Package(size_t song) const { return packages_.at(song); }
  const std::vector<PoolEntry>& Sources() const { return sources_; }
  const std::vector<Entry>& Playlist() const { return playlist_; }
  bool WasHeard(size_t song) const { return heard_.contains(song); }

 private:
  std::vector<PoolEntry> sources_;
  std::vector<size_t> packages_, remaining_;
  std::vector<unsigned> strikes_;
  std::vector<bool> hidden_;
  std::vector<Entry> playlist_;
  std::map<std::string, size_t> identities_;
  std::set<size_t> discovered_, blocked_, retired_, heard_;
  size_t cursor_ = kNoIndex, pass_ = 0;
  bool discovery_complete_ = false;
  bool require_complete_discovery_ = false;
};
}  // namespace rb_blitz::shell_music
