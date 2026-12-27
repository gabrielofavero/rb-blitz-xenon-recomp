// SPDX-License-Identifier: GPL-2.0-only
#include "library/song_management_guest.h"

#include "localization/catalog.h"

#include <algorithm>
#include <charconv>
#include <cstring>
#include <format>
#include <optional>
#include <unordered_map>

#include <rex/memory/endian.h>
#include <rex/memory/mapped_ptr.h>
#include <rex/ppc/hook.h>

#include "library/song_management.h"
#include "hooks/dlc.h"
#include "hooks/render_settings.h"
#include "platform/guest_memory.h"
#include "settings/song_management_settings.h"
#include "store/store_download_service.h"
#include "ui/notifications.h"
#include "ui/portrait_menu.h"
#if defined(RB_BLITZ_ANDROID)
#include "platform/android_song_import.h"
#endif

REX_EXTERN(__imp__sub_821D2958);
REX_EXTERN(__imp__sub_821D09A8);
REX_EXTERN(__imp__sub_822CD5D8);
REX_EXTERN(__imp__sub_82448350);

namespace rb_blitz::library::guest {
namespace {

constexpr std::string_view kPrefix = "rbbz-manage/";
constexpr size_t kMaxDepth = 5;
constexpr uint32_t kSongManager = 0x82849AF0;
constexpr uint32_t kGroupingCollectorReturn = 0x822DBCE4;
constexpr uint32_t kRandomCollectorReturn = 0x822CD614;

enum class Page { kSong, kSources, kPackage, kHide, kUnhide, kDelete, kDeleting, kRefresh };
enum class Action { kPackage, kHide, kUnhide, kDelete, kCancel, kChoose, kMember, kRefresh, kImport };

struct View {
  Page page;
  std::vector<SongSource> sources;
  size_t focus = 0;
  std::string message;
  unsigned portrait_actions = 0;
};

struct Row {
  std::string text;
  Action action;
  bool disabled = false;
};

struct CardSource {
  const Song* song = nullptr;
  const Package* package = nullptr;
};

// Only the guest UI thread accesses the session. The worker publishes job outcomes
// through the download service.
thread_local std::vector<View> g_stack;
thread_local std::optional<std::string> g_delete_job;
enum class ProviderView { kOrdinary, kSearch, kVersions, kPackage };
thread_local ProviderView g_provider;
thread_local bool g_version_routes;
thread_local bool g_versions_from_search;
thread_local bool g_view_group_versions;
thread_local uint64_t g_provider_catalog;
thread_local uint64_t g_provider_visibility;
thread_local bool g_provider_group_setting;
thread_local bool g_provider_search_inclusion;
thread_local bool g_provider_is_ordinary;
thread_local std::unordered_map<int32_t, int32_t> g_representatives;
thread_local std::unordered_map<int32_t, std::vector<int32_t>> g_version_groups;
thread_local std::vector<int32_t> g_versions;
thread_local bool g_package_from_store;
thread_local bool g_return_to_store;
thread_local bool g_changed;
thread_local bool g_deleted;
thread_local size_t g_ordinary_count;
thread_local uint64_t g_view_visibility;
thread_local uint64_t g_view_catalog;
thread_local bool g_view_search_inclusion;

thread_local std::string_view g_manage_locale;

std::string_view LocalizedText(std::string_view key) {
  return localization::Text(g_manage_locale.empty() ? localization::ActiveLocale() : g_manage_locale, key);
}

template <typename... Args>
std::string LocalizedFormat(std::string_view key, Args&&... args) {
  return std::vformat(LocalizedText(key), std::make_format_args(args...));
}

std::string SafeText(std::string_view input, size_t limit = 160) {
  std::string text;
  for (unsigned char ch : input) {
    if (text.size() == limit) {
      while (!text.empty() && (static_cast<unsigned char>(text.back()) & 0xc0) == 0x80)
        text.pop_back();
      if (!text.empty() && static_cast<unsigned char>(text.back()) >= 0xc0) text.pop_back();
      text += "...";
      break;
    }
    if (ch < 0x20 || ch == 0x7f || ch == '<' || ch == '>') ch = ' ';
    text.push_back(static_cast<char>(ch));
  }
  return text;
}

std::string SongTitle(const Song& song) {
  return song.title.empty() ? std::string(LocalizedText("recomp.library.manage.unknown_song")) : SafeText(song.title, 90);
}

std::string PackageFilename(const Package& package) {
  const auto& path = package.original_folder.empty() ? package.path : package.original_folder;
  const auto utf8 = path.filename().u8string();
  return SafeText({reinterpret_cast<const char*>(utf8.data()), utf8.size()}, 54);
}

bool CanDelete(const Package& package) {
  if (package.original_folder.empty()) return store::CanDeletePackagePath(package.path);
  return package.original_snapshot && store::CanDeletePackagePath(package.original_folder);
}

std::string SourceText(const SongSource& source) {
  if (source.song.identity.empty()) return std::string(LocalizedText("recomp.library.manage.unavailable"));
  if (!source.package) return std::string(LocalizedText("recomp.library.manage.builtin"));
  if (source.package->songs.size() == 1) return std::string(LocalizedText("recomp.library.manage.single"));
  return LocalizedFormat("recomp.library.manage.package_name", SafeText(source.package->name, 72));
}

std::string DateText(const Package& package) {
  const auto dates = Dates(package.identity);
  if (!dates || !dates->first_seen) return {};
  const auto formatted = FormatDate(dates->installed ? dates->installed : dates->first_seen,
                                    LocalizedText("recomp.library.manage.date_format"));
  if (formatted.empty()) return {};
  return dates->installed
      ? LocalizedFormat("recomp.library.manage.installed", formatted)
      : LocalizedFormat("recomp.library.manage.first_seen", formatted);
}

std::vector<Row> Rows(const View& view) {
  const auto delete_label = [](const SongSource& source) {
    return source.package && source.package->songs.size() > 1 ? std::string(LocalizedText("recomp.library.manage.delete_package")) : std::string(LocalizedText("recomp.library.manage.delete_song"));
  };
  switch (view.page) {
    case Page::kSong: {
      const auto& source = view.sources.front();
      const bool portrait = settings::AuthoredInterfacePortraitEnabled();
      const bool has_contents = source.package && source.package->songs.size() > 1;
      const bool can_delete = source.package && CanDelete(*source.package);
      std::vector<Row> rows;
      if (portrait)
        rows.push_back({std::string(LocalizedText("recomp.achievements.back")), Action::kCancel});
      if (portrait || has_contents)
        rows.push_back({std::string(LocalizedText("recomp.library.manage.see_package")),
                        Action::kPackage, !has_contents});
      if (IsHidden(source.song.identity))
        rows.push_back({std::string(LocalizedText(portrait ? "recomp.library.manage.unhide_action" :
                                                            "recomp.library.manage.unhide")), Action::kUnhide});
      else
        rows.push_back({std::string(LocalizedText(portrait ? "recomp.library.manage.hide_action" :
                                                            "recomp.library.manage.hide")),
                        Action::kHide, source.song.identity.empty()});
      if (portrait || can_delete)
        rows.push_back({portrait ? std::string(LocalizedText("recomp.library.manage.delete_action")) :
                                   delete_label(source), Action::kDelete, !can_delete});
#if defined(RB_BLITZ_ANDROID)
      rows.push_back({std::string(LocalizedText("recomp.library.manage.import")), Action::kImport});
#endif
      if (!portrait)
        rows.push_back({std::string(LocalizedText("recomp.store.cancel")), Action::kCancel});
      return rows;
    }
    case Page::kSources: {
      std::vector<Row> rows;
      for (const auto& source : view.sources)
        rows.push_back({source.package ? SafeText(source.package->name) + " (" +
                           PackageFilename(*source.package) + ")" : SourceText(source),
                        Action::kChoose});
      rows.push_back({std::string(LocalizedText("recomp.store.cancel")), Action::kCancel});
      return rows;
    }
    case Page::kPackage: {
      std::vector<Row> rows;
      for (const auto& song : view.sources.front().package->songs)
        rows.push_back({IsHidden(song.identity)
            ? LocalizedFormat("recomp.library.manage.hidden_song", SongTitle(song))
            : SongTitle(song), Action::kMember});
      return rows;
    }
    case Page::kHide: return {{std::string(LocalizedText("recomp.library.manage.hide")), Action::kHide}, {std::string(LocalizedText("recomp.store.cancel")), Action::kCancel}};
    case Page::kUnhide: return {{std::string(LocalizedText("recomp.library.manage.unhide")), Action::kUnhide}, {std::string(LocalizedText("recomp.store.cancel")), Action::kCancel}};
    case Page::kDelete: return {{delete_label(view.sources.front()), Action::kDelete}, {std::string(LocalizedText("recomp.store.cancel")), Action::kCancel}};
    case Page::kDeleting: return {};
    case Page::kRefresh: return {{std::string(LocalizedText("recomp.store.refresh")), Action::kRefresh}};
  }
  return {};
}

std::vector<std::string> Text(const View& view) {
  if (view.page == Page::kSources)
    return {std::string(LocalizedText("recomp.library.manage.choose_title")), std::string(LocalizedText("recomp.library.manage.choose_body"))};
  if (view.page == Page::kPackage)
    return {SafeText(view.sources.front().package->name), std::string(LocalizedText("recomp.library.manage.contents"))};
  if (view.page == Page::kDeleting)
    return {std::string(LocalizedText("recomp.library.manage.deleting_title")), std::string(LocalizedText("recomp.library.manage.deleting_body"))};
  if (view.page == Page::kRefresh)
    return {std::string(LocalizedText("recomp.library.manage.refresh_title")), view.message};
  const auto& source = view.sources.front();
  const auto title = SongTitle(source.song);
  if (view.page == Page::kHide) {
    return {std::string(LocalizedText("recomp.library.manage.hide_title")), settings::SongManagementSearchIncludesHidden()
        ? LocalizedFormat("recomp.library.manage.hide_confirm", title)
        : LocalizedFormat("recomp.library.manage.hide_confirm_enable", title)};
  }
  if (view.page == Page::kUnhide)
    return {std::string(LocalizedText("recomp.library.manage.unhide_title")), LocalizedFormat("recomp.library.manage.restore_confirm", title)};
  if (view.page == Page::kDelete) {
    const auto& pack = *source.package;
    if (pack.extracted || !pack.original_folder.empty())
      return {pack.songs.size() == 1 ? std::string(LocalizedText("recomp.library.manage.delete_song_folder")) : std::string(LocalizedText("recomp.library.manage.delete_package_folder")),
          LocalizedFormat("recomp.library.manage.delete_folder_confirm", PackageFilename(pack))};
    if (pack.songs.size() == 1)
      return {std::string(LocalizedText("recomp.library.manage.delete_song_title")), LocalizedFormat("recomp.library.manage.delete_song_confirm", title)};
    return {std::string(LocalizedText("recomp.library.manage.delete_package_title")), LocalizedFormat("recomp.library.manage.delete_package_confirm",
        SafeText(pack.name, 75), pack.songs.size(), title)};
  }
  auto artist = source.song.artist.empty() ? std::string(LocalizedText("recomp.music.unknown_artist")) : SafeText(source.song.artist);
  auto body = SourceText(source);
  if (source.package) {
    const auto date = DateText(*source.package);
    if (!date.empty()) body += "\n" + date;
    if (!CanDelete(*source.package))
      body += std::string(LocalizedText("recomp.library.manage.cannot_delete"));
  } else if (!settings::AuthoredInterfacePortraitEnabled() && !source.song.identity.empty()) {
    body += std::string(LocalizedText("recomp.library.manage.builtin_hint"));
  }
  if (IsHidden(source.song.identity)) body += std::string(LocalizedText("recomp.library.manage.hidden"));
  return {title, artist + "\n" + body, std::move(body)};
}

void Push(Page page, std::vector<SongSource> sources = {}, size_t focus = 0,
          std::string message = {}) {
  if (g_stack.size() >= kMaxDepth) return;
  auto& view = g_stack.emplace_back(View{page, std::move(sources), focus, std::move(message)});
  if (page == Page::kSong && settings::AuthoredInterfacePortraitEnabled()) {
    view.focus = ui::kPortraitManageBack;
    const auto rows = Rows(view);
    for (unsigned i = 0; i < rows.size(); ++i)
      if (!rows[i].disabled) view.portrait_actions |= 1u << i;
  }
}

void NotifyError(std::string message) {
  ui::notifications::Post("library.manage", ui::notifications::Level::kError,
                          std::string(LocalizedText("recomp.library.manage.title")), std::move(message));
}

void Open(std::vector<SongSource> sources, std::string empty_message) {
  if (!g_stack.empty() || store::PackageDeletionInProgress()) return;
  g_changed = false;
  g_deleted = false;
  if (store::DeletionRefreshRequired())
    Push(Page::kRefresh, {}, 0, std::string(LocalizedText("recomp.library.manage.refresh_after_deletion")));
  else if (sources.empty()) NotifyError(std::move(empty_message));
  else {
    const auto page = sources.size() == 1 ? Page::kSong : Page::kSources;
    Push(page, std::move(sources));
  }
}

void Back() {
  if (g_stack.empty() || g_delete_job || g_stack.back().page == Page::kRefresh) return;
  g_stack.pop_back();
}

bool SameSource(const SongSource& captured, const SongSource& current) {
  if (captured.song.identity != current.song.identity || bool(captured.package) != bool(current.package))
    return false;
  return !captured.package || captured.package->path == current.package->path;
}

bool SourceStillCurrent(const SongSource& source) {
  for (const auto& current : ResolveSong(source.song.key, source.song.guest_id, !source.package))
    if (SameSource(source, current)) return true;
  return false;
}

void Activate(PPCContext& ctx, uint8_t* base, size_t row) {
  if (g_stack.empty() || g_delete_job) return;
  auto& view = g_stack.back();
  const auto rows = Rows(view);
  if (row >= rows.size() || rows[row].disabled) return;
  view.focus = row;
  const auto action = rows[row].action;
  if (action == Action::kCancel) { Back(); return; }
  if (action == Action::kRefresh) return;
  const auto& source = view.sources.front();
  switch (action) {
#if defined(RB_BLITZ_ANDROID)
    case Action::kImport:
      if (!platform::OpenAndroidSongImporter())
        NotifyError(std::string(LocalizedText("recomp.library.manage.import_refused")));
      break;
#endif
    case Action::kPackage:
      if (g_stack.size() > 1 && g_stack[g_stack.size() - 2].page == Page::kPackage)
        Back();
      else
        Push(Page::kPackage, {source});
      break;
    case Action::kMember: {
      const auto& pack = *source.package;
      Push(Page::kSong, {{pack.songs[row], source.package}});
      break;
    }
    case Action::kChoose:
      Push(Page::kSong, {view.sources[row]});
      break;
    case Action::kHide:
    case Action::kUnhide: {
      const bool hide = action == Action::kHide;
      if (view.page == Page::kSong) {
        Push(hide ? Page::kHide : Page::kUnhide, {source}, 1);
        break;
      }
      const auto& identity = source.song.identity;
      const bool saved = SourceStillCurrent(source) &&
          (hide ? Hide(identity, HideReason::kManual) : Unhide(identity));
      if (!saved) {
        NotifyError(std::string(LocalizedText("recomp.library.manage.visibility_refused")));
        Back();
        break;
      }
      g_changed = true;
      g_stack.pop_back();  // confirmation
      g_stack.pop_back();  // managed song
      if (!g_stack.empty() && g_stack.back().page == Page::kSources) g_stack.pop_back();
      break;
    }
    case Action::kDelete:
      if (view.page != Page::kDelete) {
        Push(Page::kDelete, {source}, 1);
      } else if (CanDelete(*source.package) && SourceStillCurrent(source)) {
        const auto& pack = *source.package;
        store::PackageDeleteRequest request{pack.path, pack.identity, {},
                                            pack.original_folder, pack.original_snapshot};
        for (const auto& song : pack.songs) request.members.push_back(song.identity);
        dlc::ReleasePackageForDeletion(ctx, base, pack.path);
        g_delete_job = store::QueuePackageDelete(std::move(request));
        if (g_delete_job) view = {Page::kDeleting, {}, 0, {}};
        else {
          NotifyError(std::string(LocalizedText("recomp.library.manage.delete_refused")));
          Back();
        }
      } else {
        NotifyError(std::string(LocalizedText("recomp.library.manage.package_changed")));
        Back();
      }
      break;
    default: break;
  }
}

bool PollDelete() {
  if (!g_delete_job) return false;
  const auto status = store::QueryJob(*g_delete_job);
  if (status && status->state != store::JobState::kDeleted && status->state != store::JobState::kFailed)
    return false;
  g_delete_job.reset();
  if (g_stack.empty()) return false;
  if (status && status->state == store::JobState::kDeleted) {
    g_stack.clear();
    g_changed = true;
    g_deleted = true;
    return true;
  }
  std::string message =
      status && !status->detail.empty() ? SafeText(status->detail, 200) : std::string(LocalizedText("recomp.library.manage.delete_failed"));
  if (store::DeletionRefreshRequired()) {
    message += std::string(LocalizedText("recomp.library.manage.refresh_hint"));
    g_stack.back() = {Page::kRefresh, {}, 0, std::move(message)};
  } else {
    NotifyError(std::move(message));
    Back();
  }
  return true;
}

std::optional<int> ParseInt(std::string_view value) {
  int number;
  const auto result = std::from_chars(value.data(), value.data() + value.size(), number);
  if (result.ec != std::errc{} || result.ptr != value.data() + value.size()) return {};
  return number;
}

CardSource SongForCard(std::string_view row_text) {
  if (g_stack.empty()) return {};
  const auto row = ParseInt(row_text);
  if (!row || *row < 0) return {};
  const auto& view = g_stack.back();
  switch (view.page) {
    case Page::kSong:
    case Page::kHide:
    case Page::kUnhide:
    case Page::kDelete:
      return {&view.sources.front().song, view.sources.front().package.get()};
    case Page::kSources:
      if (static_cast<size_t>(*row) < view.sources.size())
        return {&view.sources[*row].song, view.sources[*row].package.get()};
      return {};
    case Page::kPackage: {
      const auto* package = view.sources.front().package.get();
      if (static_cast<size_t>(*row) < package->songs.size())
        return {&package->songs[*row], package};
      return {};
    }
    default: return {};
  }
}

std::string_view GuestString(uint8_t* base, uint32_t guest_address) {
  const auto* text = rex::memory::GuestPtr<const char*>(base, guest_address);
  size_t length = 0;
  rex::memory::PageAccess access = rex::memory::PageAccess::kNoAccess;
  if (!text || !rex::memory::QueryProtect(const_cast<char*>(text), length, access) ||
      !(static_cast<unsigned>(access) & static_cast<unsigned>(rex::memory::PageAccess::kReadOnly)))
    return {};
  const auto* end = static_cast<const char*>(std::memchr(text, 0, std::min(length, size_t{512})));
  return end ? std::string_view{text, static_cast<size_t>(end - text)} : std::string_view{};
}

std::string_view NativeContentName(PPCContext& ctx, uint8_t* base, int32_t id) {
  PPCContext lookup = ctx;
  lookup.r3.u32 = kSongManager;
  lookup.r4.s32 = id;
  __imp__sub_82448350(lookup, base);
  ctx.fpscr = lookup.fpscr;
  return GuestString(base, lookup.r3.u32);
}

struct NativeSong {
  std::string_view key;
  bool on_disc;
};

std::optional<NativeSong> ReadNativeSong(PPCContext& ctx, uint8_t* base, int32_t id) {
  PPCContext lookup = ctx;
  lookup.r3.u32 = kSongManager;
  lookup.r4.s32 = id;
  __imp__sub_821D09A8(lookup, base);
  ctx.fpscr = lookup.fpscr;
  const auto* metadata = rex::memory::GuestPtr<const uint8_t*>(base, lookup.r3.u32);
  if (!platform::GuestRangeReadable(metadata, 57)) return {};
  const auto key = GuestString(base, rex::memory::load_and_swap<uint32_t>(metadata + 52));
  if (key.empty()) return {};
  return NativeSong{key, metadata[56] != 0};
}

bool ExcludeSong(PPCContext& ctx, uint8_t* base, int32_t id, const NativeSong& native,
                 bool filter_hidden, bool filter_deleted) {
  const bool may_be_deleted = filter_deleted && !native.on_disc && IsDeletedSong(native.key, id, {});
  if (!filter_hidden && !may_be_deleted) return false;
  const auto alias = native.on_disc ? std::string_view{} : NativeContentName(ctx, base, id);
  return (may_be_deleted && (alias.empty() || IsDeletedSong(native.key, id, alias))) ||
         (filter_hidden && IsSongHidden(native.key, id, native.on_disc, alias));
}

int32_t Representative(int32_t id) {
  const auto found = g_representatives.find(id);
  return found == g_representatives.end() ? id : found->second;
}

using VersionMembers = std::unordered_map<size_t, std::vector<std::pair<size_t, int32_t>>>;

void CollectVersions(VersionMembers groups) {
  g_representatives.clear();
  g_version_groups.clear();
  for (auto& [key, members] : groups) {
    if (members.size() < 2) continue;
    std::ranges::sort(members);
    const auto representative = members.front().second;
    auto& ids = g_version_groups[representative];
    ids.reserve(members.size());
    for (auto [preference, id] : members) {
      if (g_representatives.emplace(id, representative).second) ids.push_back(id);
    }
    if (ids.size() < 2) g_version_groups.erase(representative);
  }
  if (g_provider != ProviderView::kVersions) return;
  for (int32_t id : g_versions) {
    const auto it = g_version_groups.find(Representative(id));
    if (it != g_version_groups.end()) {
      g_versions = it->second;
      return;
    }
  }
  g_versions.clear();
}

bool CardMatches(PPCContext& ctx, uint8_t* base, std::string_view request) {
  const auto split = request.find('/');
  if (split == std::string_view::npos) return false;
  const auto source = SongForCard(request.substr(0, split));
  const auto id = ParseInt(request.substr(split + 1));
  if (!source.song || !id || *id <= 0) return false;
  const auto native = ReadNativeSong(ctx, base, *id);
  if (!native || native->key != source.song->key) return false;
  if (!source.package) return native->on_disc;
  // A duplicate short name can resolve to another source in SongMgr.
  return !native->on_disc && !source.package->native_name.empty() &&
         NativeContentName(ctx, base, *id) == source.package->native_name;
}

}  // namespace

bool Query(PPCContext& ctx, uint8_t* base, std::string_view path, bool* result) {
  if (!path.starts_with(kPrefix)) return false;
  path.remove_prefix(kPrefix.size());
  *result = false;
  if (path == "active") *result = !g_stack.empty();
  else if (path == "song-actions") *result = !g_stack.empty() && g_stack.back().page == Page::kSong;
  else if (path == "prompt") *result = PortraitPromptActions() || (!g_stack.empty() && g_stack.back().page == Page::kDeleting);
  else if (path == "sources") *result = !g_stack.empty() && g_stack.back().page == Page::kSources;
  else if (path == "changed") *result = g_changed;
  else if (path == "deleted") *result = g_deleted;
  else if (path == "job-changed") *result = PollDelete();
  else if (path == "deleting") *result = !g_stack.empty() && g_stack.back().page == Page::kDeleting;
  else if (path == "refresh") *result = !g_stack.empty() && g_stack.back().page == Page::kRefresh;
  else if (path == "refresh-needed") *result = store::DeletionRefreshRequired();
  else if (path == "cancel-enabled") *result = !g_stack.empty() && !g_delete_job &&
      g_stack.back().page != Page::kRefresh;
  else if (path == "package") *result = !g_stack.empty() && g_stack.back().page == Page::kPackage;
  else if (path == "package-from-store") *result = g_package_from_store;
  else if (path == "package-return-store") *result = g_return_to_store;
  else if (path.starts_with("card-match/")) *result = CardMatches(ctx, base, path.substr(11));
  else if (path == "ordinary-empty") *result = !g_ordinary_count;
  else if (path == "versions-available") *result = !g_version_groups.empty();
  else if (path.starts_with("has-versions/")) {
    const auto id = ParseInt(path.substr(13));
    *result = id && g_version_groups.contains(Representative(*id));
  }
  else if (path == "launch-blocked") *result = store::LibraryLaunchBlocked();
  else if (path == "rebuild-ordinary") {
    *result = !g_provider_is_ordinary || g_provider_catalog != CatalogGeneration() ||
        g_provider_visibility != VisibilityGeneration() ||
        g_provider_group_setting != settings::title::group_song_versions.Get();
  }
  else if (path == "refresh-view") {
    *result = g_view_visibility != VisibilityGeneration() || g_view_catalog != CatalogGeneration() ||
              g_view_search_inclusion != settings::SongManagementSearchIncludesHidden() ||
              g_view_group_versions != settings::title::group_song_versions.Get();
  } else if (path.starts_with("disabled/") && !g_stack.empty()) {
    const auto i = ParseInt(path.substr(9));
    const auto rows = Rows(g_stack.back());
    *result = i && *i >= 0 && static_cast<size_t>(*i) < rows.size() && rows[*i].disabled;
  }
  return true;
}

bool Read(std::string_view path, std::vector<std::string>* result) {
  if (!path.starts_with(kPrefix)) return false;
  path.remove_prefix(kPrefix.size());
  if (g_stack.empty()) return true;
  if (path == "text") *result = Text(g_stack.back());
  if (path == "rows")
    for (const auto& row : Rows(g_stack.back())) result->push_back(row.text);
  return true;
}

std::optional<int32_t> VersionRepresentative(std::string_view path) {
  constexpr std::string_view prefix = "rbbz-manage/version-representative/";
  if (!path.starts_with(prefix)) return {};
  const auto id = ParseInt(path.substr(prefix.size()));
  return id ? Representative(*id) : 0;
}

std::span<const int32_t> VersionRows() { return g_versions; }

unsigned FocusIndex() { return g_stack.empty() ? 0 : static_cast<unsigned>(g_stack.back().focus); }

bool PortraitActionEnabled(unsigned index) {
  return !g_stack.empty() && index < ui::kPortraitManageControls.size() &&
      (g_stack.back().portrait_actions & (1u << index)) != 0;
}

unsigned PortraitPromptActions() {
  if (g_stack.empty()) return 0;
  switch (g_stack.back().page) {
    case Page::kHide:
    case Page::kUnhide:
    case Page::kDelete: return 2;
    case Page::kRefresh: return 1;
    default: return 0;
  }
}

std::string_view CardSongKey(std::string_view row) {
  const auto source = SongForCard(row);
  return source.song ? std::string_view(source.song->key) : std::string_view{};
}

bool Write(PPCContext& ctx, uint8_t* base, std::string_view path) {
  if (!path.starts_with(kPrefix)) return false;
  path.remove_prefix(kPrefix.size());
  if (path.starts_with("locale/")) {
    const auto locale = std::ranges::find(localization::kLocales, path.substr(7));
    g_manage_locale = locale == localization::kLocales.end() ? std::string_view{} : *locale;
  } else if (path == "version-routes") g_version_routes = true;
  else if (path == "search") g_provider = ProviderView::kSearch;
  else if (path == "ordinary") {
    g_provider = ProviderView::kOrdinary;
    g_versions.clear();
  } else if (path == "package-provider") g_provider = ProviderView::kPackage;
  else if (path == "versions-provider") g_provider = ProviderView::kVersions;
  else if (path.starts_with("open-versions/")) {
    const auto id = ParseInt(path.substr(14));
    if (id) {
      const auto group = g_version_groups.find(Representative(*id));
      if (group != g_version_groups.end()) {
        g_versions = group->second;
        g_versions_from_search = g_provider == ProviderView::kSearch;
        g_provider = ProviderView::kVersions;
      }
    }
  } else if (path == "package-from-store") g_package_from_store = true;
  else if (path == "package-return-store") {
    g_package_from_store = false;
    g_return_to_store = true;
  } else if (path == "package-returned") g_return_to_store = false;
  else if (path == "view-current") {
    g_view_visibility = g_provider_visibility;
    g_view_catalog = g_provider_catalog;
    g_view_search_inclusion = g_provider_search_inclusion;
    g_view_group_versions = g_provider_group_setting;
  } else if (path == "back") Back();
  else if ((path == "previous-action" || path == "next-action" ||
            path == "action-above" || path == "action-below") && !g_stack.empty()) {
    auto& view = g_stack.back();
    if (PortraitPromptActions() == 2) view.focus = 1 - view.focus;
    if (view.page == Page::kSong)
      view.focus = ui::PortraitManageMoveFocus(view.focus, view.portrait_actions,
          path == "previous-action" || path == "action-above" ? -1 : 1,
          path == "action-above" || path == "action-below");
  }
  else if (path == "reopen-refresh" && store::DeletionRefreshRequired()) Open({}, {});
  else if (path == "exit" && !g_delete_job) {
    g_stack.clear();
    g_changed = false;
    g_deleted = false;
    g_package_from_store = false;
    g_return_to_store = false;
  }
  else if (path.starts_with("row/")) {
    const auto i = ParseInt(path.substr(4));
    if (i && *i >= 0) Activate(ctx, base, *i);
  } else if (path.starts_with("offer/")) {
    const auto offer = store::FindRegisteredOffer(path.substr(6));
    if (offer)
      Open(ResolveOffer(offer->artist, offer->song), std::string(LocalizedText("recomp.library.manage.offer_unavailable")));
  } else if (path.starts_with("song/")) {
    path.remove_prefix(5);
    const auto sep = path.find('/');
    if (sep == std::string_view::npos || path.size() < sep + 4) return true;
    const auto id = ParseInt(path.substr(0, sep));
    const char source = path[sep + 1];
    if (id && *id > 0 && path[sep + 2] == '/' && (source == '0' || source == '1')) {
      const auto key = path.substr(sep + 3);
      const bool on_disc = source == '1';
      auto sources = ResolveSong(key, *id, on_disc);
      if (!on_disc && sources.size() > 1)
        sources = ResolveSong(key, *id, false, NativeContentName(ctx, base, *id));
      Open(std::move(sources), std::string(LocalizedText("recomp.library.manage.source_unknown")));
    }
  }
  return true;
}

}  // namespace rb_blitz::library::guest

REX_HOOK_RAW(sub_821D2958) {
  using namespace rb_blitz;
  using namespace rb_blitz::library;
  using namespace rb_blitz::library::guest;
  const auto caller = ctx.lr;
  const auto vector = ctx.r4.u32;
  __imp__sub_821D2958(ctx, base);
  const bool grouping = caller == kGroupingCollectorReturn;
  if (!grouping && caller != kRandomCollectorReturn) return;
  auto* range = rex::memory::GuestPtr<uint8_t*>(base, vector);
  if (!platform::GuestRangeReadable(range, 12)) return;
  auto begin = rex::memory::load_and_swap<uint32_t>(range);
  auto end = rex::memory::load_and_swap<uint32_t>(range + 4);
  if (end < begin || (end - begin) % 4 || end - begin > 4 * 100000) return;
  const auto catalog = CatalogGeneration();
  const auto visibility = VisibilityGeneration();
  const bool group_setting = settings::title::group_song_versions.Get();
  const bool search_inclusion = settings::SongManagementSearchIncludesHidden();
  const bool ordinary = g_provider == ProviderView::kOrdinary;
  const bool project = grouping && g_provider != ProviderView::kPackage;
  const bool group_versions = project && g_version_routes && group_setting &&
      HasSongVersions();
  const bool include_hidden = grouping && (g_provider == ProviderView::kPackage ||
      ((g_provider == ProviderView::kSearch ||
        (g_provider == ProviderView::kVersions && g_versions_from_search)) &&
       search_inclusion));
  const bool filter_hidden = !include_hidden && HiddenCount();
  const bool filter_deleted = HasDeletedSongs();
  VersionMembers members;
  auto* data = rex::memory::GuestPtr<uint8_t*>(base, begin);
  if (begin != end && (filter_hidden || filter_deleted || group_versions)) {
    if (!platform::GuestRangeReadable(data, end - begin)) return;
    size_t accepted = 0;
    for (size_t offset = 0; offset < end - begin; offset += 4) {
      const auto id = rex::memory::load_and_swap<int32_t>(data + offset);
      if (const auto native = ReadNativeSong(ctx, base, id)) {
        if (ExcludeSong(ctx, base, id, *native, filter_hidden, filter_deleted)) continue;
        if (group_versions) {
          bool ambiguous = false;
          auto version = FindSongVersion(native->key, id, native->on_disc, {}, &ambiguous);
          if (ambiguous && !native->on_disc)
            version = FindSongVersion(native->key, id, false, NativeContentName(ctx, base, id));
          if (version) members[version->group].emplace_back(version->preference, id);
        }
      }
      rex::memory::store_and_swap<int32_t>(data + accepted, id);
      accepted += 4;
    }
    end = begin + static_cast<uint32_t>(accepted);
    rex::memory::store_and_swap<uint32_t>(range + 4, end);
  }
  if (project) {
    // A publication during collection invalidates group numbers from the old snapshot.
    if (catalog != CatalogGeneration()) members.clear();
    CollectVersions(std::move(members));
    if (ordinary && !g_version_groups.empty()) {
      size_t accepted = 0;
      for (size_t offset = 0; offset < end - begin; offset += 4) {
        const auto id = rex::memory::load_and_swap<int32_t>(data + offset);
        if (Representative(id) != id) continue;
        rex::memory::store_and_swap<int32_t>(data + accepted, id);
        accepted += 4;
      }
      end = begin + static_cast<uint32_t>(accepted);
      rex::memory::store_and_swap<uint32_t>(range + 4, end);
    }
    g_provider_catalog = catalog;
    g_provider_visibility = visibility;
    g_provider_group_setting = group_setting;
    g_provider_search_inclusion = search_inclusion;
    g_provider_is_ordinary = ordinary;
    if (ordinary) g_ordinary_count = (end - begin) / 4;
  }
}

REX_HOOK_RAW(sub_822CD5D8) {
  using namespace rb_blitz::library::guest;
  if (!g_ordinary_count || rb_blitz::store::LibraryLaunchBlocked()) {
    ctx.r3.u64 = 0;
    return;
  }
  __imp__sub_822CD5D8(ctx, base);
}
