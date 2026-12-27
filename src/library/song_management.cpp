// SPDX-License-Identifier: GPL-2.0-only
#include "library/song_management.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <locale>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <utility>

#include <nlohmann/json.hpp>

#include "fs/atomic_file.h"
#include "store/store_library.h"
#include "util/sha256.h"

namespace rb_blitz::library {
namespace {

using Json = nlohmann::json;
constexpr std::size_t kMaxStateBytes = 32 * 1024 * 1024;
constexpr std::size_t kMaxStateEntries = 150000;
constexpr std::size_t kBuiltIn = SIZE_MAX;

struct HideRecord {
  HideReason reason;
  int64_t first_hidden;
};

struct PersistentState {
  std::map<std::string, HideRecord, std::less<>> hidden;
  std::map<std::string, PackageDates, std::less<>> dates;
  uint64_t visibility_generation = 0;
};

struct SongRef {
  std::size_t package;
  std::size_t song;
};

struct DeletedSong {
  int32_t guest_id;
  std::string native_name;
  uint64_t revision;
};

struct Catalog {
  bool ready = false;
  uint64_t generation = 0;
  std::vector<Song> built_in;
  std::vector<Package> packages;
  std::map<std::string, std::vector<SongRef>, std::less<>> by_key;
  std::map<int32_t, std::vector<SongRef>> by_guest_id;
  std::map<std::filesystem::path, std::size_t> by_path;
  SongVersionIndex versions;
  // Keep enough source information to filter old guest rows until native discovery completes.
  std::map<std::string, std::vector<DeletedSong>, std::less<>> deleted_by_key;

  const Song& At(SongRef ref) const {
    return ref.package == kBuiltIn ? built_in[ref.song] : packages[ref.package].songs[ref.song];
  }

  void Index() {
    by_key.clear();
    by_guest_id.clear();
    by_path.clear();
    std::vector<const Song*> songs;
    const auto add = [this, &songs](SongRef ref) {
      const auto& song = At(ref);
      by_key[song.key].push_back(ref);
      if (song.guest_id > 0) by_guest_id[song.guest_id].push_back(ref);
      if (!song.identity.empty()) songs.push_back(&song);
    };
    for (std::size_t i = 0; i < built_in.size(); ++i) add({kBuiltIn, i});
    for (std::size_t p = 0; p < packages.size(); ++p) {
      by_path.try_emplace(packages[p].path, p);
      for (std::size_t i = 0; i < packages[p].songs.size(); ++i) add({p, i});
    }
    versions = IndexSongVersions(songs);
  }

  std::span<const SongRef> Candidates(std::string_view key, int32_t guest_id) const {
    if (key.empty()) {
      const auto it = by_guest_id.find(guest_id);
      if (it != by_guest_id.end()) return it->second;
      return {};
    }
    const auto it = by_key.find(key);
    if (it != by_key.end()) return it->second;
    return {};
  }

  bool Matches(SongRef ref, int32_t guest_id, std::optional<bool> on_disc,
               std::string_view native_content_name) const {
    const auto found_id = At(ref).guest_id;
    return (!on_disc || (ref.package == kBuiltIn) == *on_disc) &&
           (guest_id <= 0 || found_id <= 0 || found_id == guest_id) &&
           (native_content_name.empty() ||
            (ref.package != kBuiltIn && packages[ref.package].native_name == native_content_name));
  }

  std::string_view KnownContentName(std::span<const SongRef> refs, int32_t guest_id,
                                    std::optional<bool> on_disc, std::string_view name) const {
    if (name.empty() || refs.size() < 2) return {};
    // A name is only a discriminator within the native key and ID candidates.
    // Unrecognized mount spellings leave the original ambiguity intact.
    if (std::ranges::any_of(refs, [&](SongRef ref) { return Matches(ref, guest_id, on_disc, name); }))
      return name;
    return {};
  }
};

struct SharedState {
  std::mutex state_writer;
  std::filesystem::path state_file;
  std::shared_ptr<const PersistentState> state{std::make_shared<const PersistentState>()};
  std::mutex catalog_writer;
  std::shared_ptr<const Catalog> catalog{std::make_shared<const Catalog>()};
};

SharedState& Shared() {
  static SharedState shared;
  return shared;
}

bool Fail(std::string* error, std::string message) {
  if (error) *error = std::move(message);
  return false;
}

bool IsDigest(std::string_view value) {
  return value.size() == util::kSha256HexSize &&
         value.find_first_not_of("0123456789abcdef") == std::string_view::npos;
}

bool ValidSongIdentity(std::string_view value) {
  return (value.starts_with("b:") || value.starts_with("d:")) && IsDigest(value.substr(2));
}

int64_t UtcNow() {
  return std::chrono::duration_cast<std::chrono::seconds>(
      std::chrono::system_clock::now().time_since_epoch()).count();
}

std::string SongIdentity(char kind, std::string_view source, std::string_view key) {
  if (source.empty() || key.empty()) return {};
  util::Sha256 hash;
  hash.Update(source);
  hash.Update("\0", 1);
  hash.Update(key);
  return std::string{kind, ':'} + util::ToHex(hash.Final());
}

bool ReadState(const std::filesystem::path& path, PersistentState* state, std::string* error) {
  std::ifstream file(path, std::ios::binary | std::ios::ate);
  if (!file) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec) && !ec) return true;
    return Fail(error, "Cannot open song management data");
  }
  const auto end = file.tellg();
  if (end <= 0 || static_cast<uint64_t>(end) > kMaxStateBytes)
    return Fail(error, "Invalid song management data size");
  const auto size = static_cast<std::size_t>(end);
  std::string bytes(size, '\0');
  if (!file.seekg(0) || !file.read(bytes.data(), static_cast<std::streamsize>(bytes.size())))
    return Fail(error, "Cannot read song management data");

  try {
    const auto limit_depth = [](int depth, Json::parse_event_t, Json&) {
      if (depth > 8) throw std::runtime_error("unexpected nesting");
      return true;
    };
    const Json root = Json::parse(bytes, limit_depth);
    const auto& version = root.at("version");
    const auto& hidden = root.at("hidden");
    const auto& dates = root.at("package_dates");
    if (!version.is_number_integer() || version != 1 || !hidden.is_object() || !dates.is_object() ||
        hidden.size() > kMaxStateEntries || dates.size() > kMaxStateEntries)
      return Fail(error, "Unsupported song management data format");

    PersistentState loaded;
    for (const auto& [identity, record] : hidden.items()) {
      const auto& stamp = record.at("first_hidden");
      const auto reason = record.at("reason").get<std::string>();
      if (!ValidSongIdentity(identity) || !stamp.is_number_integer() || stamp.get<int64_t>() <= 0 ||
          (reason != "manual" && reason != "load_failure"))
        return Fail(error, "Invalid song management hide record");
      loaded.hidden.emplace(identity, HideRecord{reason == "manual" ? HideReason::kManual
          : HideReason::kLoadFailure, stamp.get<int64_t>()});
    }
    for (const auto& [identity, record] : dates.items()) {
      const auto& seen = record.at("first_seen");
      const auto& installed = record.at("installed");
      if (!IsDigest(identity) || !seen.is_number_integer() || !installed.is_number_integer() ||
          seen.get<int64_t>() <= 0 || installed.get<int64_t>() < 0)
        return Fail(error, "Invalid song management date record");
      loaded.dates.emplace(identity, PackageDates{seen.get<int64_t>(), installed.get<int64_t>()});
    }
    *state = std::move(loaded);
    return true;
  } catch (const std::exception&) {
    return Fail(error, "Malformed song management data");
  }
}

bool SaveState(const std::filesystem::path& path, const PersistentState& state, std::string* error) {
  if (state.hidden.size() > kMaxStateEntries || state.dates.size() > kMaxStateEntries)
    return Fail(error, "Song management data limit reached");
  Json hidden = Json::object();
  Json dates = Json::object();
  for (const auto& [identity, record] : state.hidden) {
    hidden[identity] = {{"first_hidden", record.first_hidden},
                        {"reason", record.reason == HideReason::kManual ? "manual" : "load_failure"}};
  }
  for (const auto& [identity, record] : state.dates) {
    dates[identity] = {{"first_seen", record.first_seen}, {"installed", record.installed}};
  }
  const auto bytes = Json{{"version", 1}, {"hidden", std::move(hidden)},
                          {"package_dates", std::move(dates)}}.dump() + '\n';
  if (bytes.size() > kMaxStateBytes) return Fail(error, "Song management data limit reached");
  return fs::WriteAtomic(path, bytes, error);
}

bool SameVisibility(const PersistentState& left, const PersistentState& right) {
  return std::ranges::equal(left.hidden, right.hidden, {},
                            [](const auto& entry) { return std::string_view(entry.first); },
                            [](const auto& entry) { return std::string_view(entry.first); });
}

void PublishState(SharedState& shared, std::shared_ptr<PersistentState> state) {
  const auto previous = std::atomic_load(&shared.state);
  state->visibility_generation = previous->visibility_generation + !SameVisibility(*previous, *state);
  std::atomic_store(&shared.state, std::shared_ptr<const PersistentState>(std::move(state)));
}

template <typename Edit>
bool EditState(Edit edit, std::string* error) {
  if (error) error->clear();
  auto& shared = Shared();
  const std::lock_guard guard(shared.state_writer);
  if (shared.state_file.empty()) return Fail(error, "Song management storage is unavailable");
  fs::FileLock lock;
  if (!lock.Acquire(shared.state_file, error)) return false;
  auto updated = std::make_shared<PersistentState>();
  if (!ReadState(shared.state_file, updated.get(), error)) return false;
  if (edit(*updated) && !SaveState(shared.state_file, *updated, error)) return false;
  PublishState(shared, std::move(updated));
  return true;
}

template <typename Edit>
void EditCatalog(Edit edit) {
  auto& shared = Shared();
  const std::lock_guard guard(shared.catalog_writer);
  auto next = std::make_shared<Catalog>(*std::atomic_load(&shared.catalog));
  if (!edit(*next)) return;
  next->Index();
  ++next->generation;
  std::atomic_store(&shared.catalog, std::shared_ptr<const Catalog>(std::move(next)));
}

}  // namespace

std::string BuiltInSongIdentity(std::string_view content_family, std::string_view key) {
  return SongIdentity('b', content_family, key);
}

std::string DlcSongIdentity(std::string_view package_identity, std::string_view key) {
  return IsDigest(package_identity) ? SongIdentity('d', package_identity, key) : std::string{};
}

bool InitializeState(const std::filesystem::path& user_data_root, std::string* error) {
  if (error) error->clear();
  if (user_data_root.empty()) return Fail(error, "Song management user data root is unavailable");
  auto& shared = Shared();
  const std::lock_guard guard(shared.state_writer);
  const auto file = user_data_root / "song_management.json";
  auto loaded = std::make_shared<PersistentState>();
  if (!ReadState(file, loaded.get(), error)) return false;
  shared.state_file = file;
  PublishState(shared, std::move(loaded));
  return true;
}

bool Hide(std::string_view identity, HideReason reason, std::string* error) {
  if (!ValidSongIdentity(identity)) return Fail(error, "Song identity could not be resolved");
  return EditState([&](PersistentState& state) {
    return state.hidden.try_emplace(std::string(identity), HideRecord{reason, UtcNow()}).second;
  }, error);
}

bool Unhide(std::string_view identity, std::string* error) {
  if (!ValidSongIdentity(identity)) return Fail(error, "Song identity could not be resolved");
  return EditState([&](PersistentState& state) {
    return state.hidden.erase(std::string(identity)) != 0;
  }, error);
}

bool UnhideAll(std::string* error) {
  return EditState([](PersistentState& state) {
    if (state.hidden.empty()) return false;
    state.hidden.clear();
    return true;
  }, error);
}

std::size_t HiddenCount() { return std::atomic_load(&Shared().state)->hidden.size(); }

bool IsHidden(std::string_view identity) { return std::atomic_load(&Shared().state)->hidden.contains(identity); }

std::optional<PackageDates> Dates(std::string_view package_identity) {
  const auto state = std::atomic_load(&Shared().state);
  const auto found = state->dates.find(package_identity);
  if (found == state->dates.end()) return std::nullopt;
  return found->second;
}

bool RecordInstalled(std::string_view package_identity, std::string* error) {
  if (!IsDigest(package_identity)) return Fail(error, "Package identity could not be resolved");
  return EditState([&](PersistentState& state) {
    const auto now = UtcNow();
    auto [entry, added] = state.dates.try_emplace(std::string(package_identity), PackageDates{now, now});
    if (added) return true;
    if (entry->second.installed == now) return false;
    entry->second.installed = now;
    return true;
  }, error);
}

std::string FormatDate(int64_t utc_seconds, std::string_view format) {
  if (utc_seconds <= 0 || format.empty()) return {};
  const auto time = static_cast<std::time_t>(utc_seconds);
  std::tm local{};
#if defined(_WIN32)
  if (localtime_s(&local, &time) != 0) return {};
#else
  if (!localtime_r(&time, &local)) return {};
#endif
  std::ostringstream out;
  out.imbue(std::locale::classic());
  const std::string pattern(format);
  out << std::put_time(&local, pattern.c_str());
  return out.str();
}

void SetBuiltInSongs(std::string_view content_family, std::vector<Song> songs) {
  for (auto& song : songs) song.identity = BuiltInSongIdentity(content_family, song.key);
  std::erase_if(songs, [](const auto& song) { return song.identity.empty(); });
  EditCatalog([&](Catalog& catalog) {
    catalog.built_in = std::move(songs);
    return true;
  });
}

bool ObservePackages(std::span<const Package> packages, std::string* error) {
  if (error) error->clear();
  const auto current = std::atomic_load(&Shared().state);
  if (std::ranges::all_of(packages, [&](const Package& package) {
        return current->dates.contains(package.identity);
      })) return true;
  return EditState([&](PersistentState& state) {
    bool changed = false;
    const auto now = UtcNow();
    for (const auto& package : packages) {
      if (IsDigest(package.identity))
        changed |= state.dates.try_emplace(package.identity, PackageDates{now, 0}).second;
    }
    return changed;
  }, error);
}

void PublishPackages(std::vector<Package> packages) {
  EditCatalog([&](Catalog& catalog) {
    catalog.packages = std::move(packages);
    catalog.ready = true;
    return true;
  });
}

void InvalidateCatalog() {
  EditCatalog([](Catalog& catalog) {
    if (!catalog.ready) return false;
    catalog.ready = false;
    return true;
  });
}

void ForgetPackage(const std::filesystem::path& path, uint64_t deletion_revision) {
  const auto normalized = path.lexically_normal();
  EditCatalog([&](Catalog& catalog) {
    return std::erase_if(catalog.packages, [&](const Package& package) {
      if (package.path != normalized) return false;
      for (const auto& song : package.songs)
        catalog.deleted_by_key[song.key].push_back({song.guest_id, package.native_name, deletion_revision});
      return true;
    }) != 0;
  });
}

void ClearDeletedSongs(uint64_t discovered_revision) {
  if (!HasDeletedSongs()) return;
  EditCatalog([&](Catalog& catalog) {
    bool changed = false;
    for (auto it = catalog.deleted_by_key.begin(); it != catalog.deleted_by_key.end();) {
      changed |= std::erase_if(it->second, [&](const DeletedSong& song) {
        return song.revision <= discovered_revision;
      }) != 0;
      if (it->second.empty()) it = catalog.deleted_by_key.erase(it);
      else ++it;
    }
    return changed;
  });
}

bool HasDeletedSongs() { return !std::atomic_load(&Shared().catalog)->deleted_by_key.empty(); }

bool IsDeletedSong(std::string_view key, int32_t guest_id, std::string_view native_content_name) {
  const auto catalog = std::atomic_load(&Shared().catalog);
  const auto deleted = catalog->deleted_by_key.find(key);
  if (deleted == catalog->deleted_by_key.end()) return false;
  const auto matching_id = [&](const DeletedSong& song) {
    return guest_id <= 0 || song.guest_id <= 0 || song.guest_id == guest_id;
  };
  if (!std::ranges::any_of(deleted->second, matching_id)) return false;
  if (native_content_name.empty()) return true;
  if (std::ranges::any_of(deleted->second, [&](const DeletedSong& song) {
        return matching_id(song) && song.native_name == native_content_name;
      })) return true;
  // An ambiguous row may still point at the deleted package. Only retain it
  // if the native name identifies a surviving source.
  return std::ranges::none_of(catalog->Candidates(key, guest_id), [&](SongRef ref) {
    return catalog->Matches(ref, guest_id, false, native_content_name);
  });
}

bool CatalogReady() { return std::atomic_load(&Shared().catalog)->ready; }
bool IsCataloguedPackage(const std::filesystem::path& path, std::string_view identity) {
  const auto package = FindCataloguedPackage(path);
  return package && package->identity == identity;
}

std::shared_ptr<const Package> FindCataloguedPackage(const std::filesystem::path& path) {
  const auto catalog = std::atomic_load(&Shared().catalog);
  if (!catalog->ready) return {};
  const auto found = catalog->by_path.find(path.lexically_normal());
  if (found == catalog->by_path.end()) return {};
  return {catalog, &catalog->packages[found->second]};
}
uint64_t CatalogGeneration() { return std::atomic_load(&Shared().catalog)->generation; }

bool HasSongVersions() { return !std::atomic_load(&Shared().catalog)->versions.empty(); }

std::optional<SongVersion> FindSongVersion(std::string_view key, int32_t guest_id, bool on_disc,
                                          std::string_view native_name, bool* ambiguous) {
  if (ambiguous) *ambiguous = false;
  const auto catalog = std::atomic_load(&Shared().catalog);
  const auto refs = catalog->Candidates(key, guest_id);
  const auto name = catalog->KnownContentName(refs, guest_id, on_disc, native_name);
  const Song* resolved = nullptr;
  for (auto ref : refs) {
    if (!catalog->Matches(ref, guest_id, on_disc, name)) continue;
    const auto& song = catalog->At(ref);
    if (resolved && resolved->identity != song.identity) {
      if (ambiguous) *ambiguous = true;
      return {};
    }
    resolved = &song;
  }
  if (!resolved) return {};
  const auto version = catalog->versions.find(resolved->identity);
  return version == catalog->versions.end() ? std::nullopt : std::optional(version->second);
}
uint64_t VisibilityGeneration() { return std::atomic_load(&Shared().state)->visibility_generation; }

std::vector<SongSource> ResolveSong(std::string_view key, int32_t guest_id,
                                   std::optional<bool> on_disc, std::string_view native_content_name) {
  const auto catalog = std::atomic_load(&Shared().catalog);
  const auto refs = catalog->Candidates(key, guest_id);
  const auto name = catalog->KnownContentName(refs, guest_id, on_disc, native_content_name);
  std::vector<SongSource> result;
  for (const auto ref : refs) {
    if (!catalog->Matches(ref, guest_id, on_disc, name)) continue;
    SongSource source{catalog->At(ref), {}};
    if (ref.package != kBuiltIn) source.package = {catalog, &catalog->packages[ref.package]};
    result.push_back(std::move(source));
  }
  return result;
}

std::vector<SongSource> ResolveOffer(std::string_view artist, std::string_view title) {
  const auto wanted_artist = store::NormalizeSongField(artist);
  const auto wanted_title = store::NormalizeSongField(title);
  if (wanted_artist.empty() || wanted_title.empty()) return {};
  const auto catalog = std::atomic_load(&Shared().catalog);
  std::vector<SongSource> result;
  for (const auto& package : catalog->packages) {
    for (const auto& song : package.songs) {
      if (store::NormalizeSongField(song.artist) == wanted_artist &&
          store::NormalizeSongField(song.title) == wanted_title)
        result.push_back({song, {catalog, &package}});
    }
  }
  return result;
}

bool IsSongHidden(std::string_view key, int32_t guest_id, std::optional<bool> on_disc,
                  std::string_view native_content_name) {
  const auto state = std::atomic_load(&Shared().state);
  if (state->hidden.empty()) return false;
  const auto catalog = std::atomic_load(&Shared().catalog);
  const auto refs = catalog->Candidates(key, guest_id);
  const auto name = catalog->KnownContentName(refs, guest_id, on_disc, native_content_name);
  bool found = false;
  for (const auto ref : refs) {
    if (!catalog->Matches(ref, guest_id, on_disc, name)) continue;
    if (!state->hidden.contains(catalog->At(ref).identity)) return false;
    found = true;
  }
  return found;
}

bool IsHiddenSong(std::string_view key, const std::filesystem::path& package_path) {
  const auto state = std::atomic_load(&Shared().state);
  if (state->hidden.empty()) return false;
  const auto catalog = std::atomic_load(&Shared().catalog);
  if (package_path.empty()) {
    return std::ranges::any_of(catalog->built_in, [&](const Song& song) {
      return song.key == key && state->hidden.contains(song.identity);
    });
  }
  const auto package = catalog->by_path.find(package_path.lexically_normal());
  if (package == catalog->by_path.end()) return false;
  return std::ranges::any_of(catalog->packages[package->second].songs, [&](const Song& song) {
    return song.key == key && state->hidden.contains(song.identity);
  });
}

}  // namespace rb_blitz::library
