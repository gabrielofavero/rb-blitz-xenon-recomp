// SPDX-License-Identifier: GPL-2.0-only
#include "check.h"
#include "ui/download_prompt.h"
#include "ui/notification_overlay.h"
#include "ui/notifications.h"
#include "store/store_catalogue_status.h"
#include "store/store_search.h"
#include "store/store_settings.h"

#include <thread>
#include <vector>

namespace n = rb_blitz::ui::notifications;
namespace s = rb_blitz::store;
using namespace std::chrono_literals;

void TestBannerPlacement() {
  rb_blitz::test::BeginCase("landscape banners follow the menu header");
  const rb_blitz::ui::PortraitViewport tall_inset{804, 1748, 0, 320, 804, 1360};
  CHECK_TRUE(std::abs(n::BannerTop(1280, 900, 720, 90, 8, {}) - 215.31f) < .01f);
  CHECK_TRUE(std::abs(n::BannerTop(1280, 720, 720, 90, 8, tall_inset) - 125.31f) < .01f);
  CHECK_EQ(n::BannerTop(320, 180, 180, 160, 8, {}), 12.f);
}

void TestSnackbarPlacement() {
  rb_blitz::test::BeginCase("portrait snackbars clear the safe insets and footer");
  const rb_blitz::ui::PortraitViewport phone{804, 1748, 40, 118, 754, 1562};
  const auto area = n::SnackbarArea(402, 874, 874, phone);
  CHECK_EQ(area.left, 32.f);
  CHECK_EQ(area.right, 385.f);
  CHECK_EQ(area.top, 67.f);
  CHECK_TRUE(area.bottom > 700.f);
  CHECK_TRUE(area.bottom < 780.f);
  const auto letterboxed = n::SnackbarArea(402, 874, 640, phone);
  CHECK_TRUE(letterboxed.bottom < 680.f);
  const auto tablet = n::SnackbarArea(768, 1024, 1024, {});
  CHECK_EQ(tablet.left, 104.f);
  CHECK_EQ(tablet.right, 664.f);
}

void TestSnackbarClose() {
  using Phase = rb_blitz::ui::download_prompt::PointerPhase;
  constexpr auto touch = n::PointerSource::kTouch;
  constexpr auto mouse = n::PointerSource::kMouse;
  rb_blitz::test::BeginCase("snackbar close owns its press and cancels when dragged away");
  n::Queue queue;
  n::CloseButton button;
  const auto now = n::Queue::Clock::now();
  const n::Notice notice{"search", n::Level::kInfo, "Search", "Matches"};
  queue.Post(notice, now);
  const n::CloseButton::Target target{queue.Tick(now)->id, {.8f, .7f, .95f, .8f}};
  button.Present(target);
  CHECK_FALSE(button.Pointer(queue, touch, Phase::kDown, .7f, .75f));
  CHECK_TRUE(button.Pointer(queue, touch, Phase::kDown, .9f, .75f));
  CHECK_FALSE(button.Pointer(queue, mouse, Phase::kUp, .9f, .75f));
  CHECK_TRUE(button.Pointer(queue, touch, Phase::kMove, .7f, .75f));
  CHECK_TRUE(button.Pointer(queue, touch, Phase::kUp, .9f, .75f));
  CHECK_FALSE(queue.Tick(now)->dismissing);
  CHECK_TRUE(button.Pointer(queue, touch, Phase::kDown, .9f, .75f));
  CHECK_TRUE(button.Pointer(queue, touch, Phase::kCancel, .9f, .75f));
  CHECK_FALSE(queue.Tick(now)->dismissing);

  rb_blitz::test::BeginCase("a close press only dismisses the notice it started on");
  CHECK_TRUE(button.Pointer(queue, mouse, Phase::kDown, .9f, .75f));
  auto replacement = notice;
  replacement.description = "More matches";
  queue.Post(replacement, now);
  auto frame = queue.Tick(now);
  CHECK_TRUE(frame->id != target.id);
  CHECK_TRUE(button.Pointer(queue, mouse, Phase::kUp, .9f, .75f));
  CHECK_FALSE(queue.Tick(now)->dismissing);
  button.Present(n::CloseButton::Target{frame->id, target.bounds});
  CHECK_TRUE(button.Pointer(queue, touch, Phase::kDown, .9f, .75f));
  CHECK_TRUE(button.Pointer(queue, touch, Phase::kUp, .9f, .75f));
  const auto closed = n::Queue::Clock::now();
  CHECK_TRUE(queue.Tick(closed)->dismissing);
  queue.Post(replacement, closed);
  CHECK_TRUE(queue.Tick(closed)->dismissing);
  CHECK_FALSE(queue.Tick(closed + 1s).has_value());
  queue.Post(replacement, closed + 2s);
  CHECK_FALSE(queue.Tick(closed + 2s).has_value());
}

void TestTiming() {
  rb_blitz::test::BeginCase("presentation clock, pop animation, duplicate suppression, cooldown");
  n::Queue queue;
  const auto start = n::Queue::Clock::now();
  const n::Notice info{"info", n::Level::kInfo, "Title", "Description"};
  queue.Post(info, start);
  const auto shown = start + 1h;
  CHECK_EQ(queue.Tick(shown)->visibility, 0);
  CHECK_TRUE(queue.Tick(shown + 125ms)->visibility > 0);
  CHECK_TRUE(queue.Tick(shown + 125ms)->visibility < 1);
  CHECK_EQ(queue.Tick(shown + 250ms)->visibility, 1);
  queue.Post(info, shown + 5s);  // Polling/repeated failures cannot extend reading time.
  CHECK_TRUE(queue.Tick(shown + 5900ms)->visibility < 1);
  CHECK_FALSE(queue.Tick(shown + 6s).has_value());
  queue.Post(info, shown + 7s);
  CHECK_FALSE(queue.Tick(shown + 7s).has_value());
  queue.Post(info, shown + 37s);
  CHECK_TRUE(queue.Tick(shown + 37s).has_value());
  queue.Dismiss("info", shown + 38s);
  queue.Post(info, shown + 38100ms);  // A retried operation gets fresh feedback.
  CHECK_EQ(queue.Tick(shown + 38100ms)->visibility, 0);
  CHECK_TRUE(queue.Tick(shown + 38500ms).has_value());
  queue.Dismiss("info", shown + 39s);
  CHECK_FALSE(queue.Tick(shown + 40s).has_value());
  queue.Post(info, shown + 41s);
  CHECK_TRUE(queue.Tick(shown + 41s).has_value());
}

void TestQueue() {
  rb_blitz::test::BeginCase("severity priority, FIFO ties, capacity, replacement and dismissal");
  n::Queue queue;
  const auto now = n::Queue::Clock::now();
  for (size_t i = 0; i < n::Queue::kCapacity; ++i)
    queue.Post({std::to_string(i), n::Level::kError, "Error", "Details"}, now);
  queue.Post({"noise", n::Level::kInfo, "Info", "Details"}, now);
  for (size_t i = 0; i < n::Queue::kCapacity; ++i) {
    auto frame = queue.Tick(now + std::chrono::seconds(10 * i));
    CHECK_TRUE(frame.has_value());
    CHECK_TRUE(frame->notice.key == std::to_string(i));
  }
  CHECK_FALSE(queue.Tick(now + 200s).has_value());

  queue.Post({"info", n::Level::kInfo, "Info", "Details"}, now);
  queue.Post({"warning", n::Level::kWarning, "Warning", "Details"}, now);
  queue.Post({"error", n::Level::kError, "Error", "Details"}, now);
  CHECK_TRUE(queue.Tick(now)->notice.key == "error");
  queue.Dismiss("error", now + 1s);
  CHECK_TRUE(queue.Tick(now + 1100ms)->visibility < 1);
  CHECK_TRUE(queue.Tick(now + 1400ms)->notice.key == "warning");
  queue.Post({"warning", n::Level::kInfo, "Recovered", "New details"}, now + 2s);
  CHECK_TRUE(queue.Tick(now + 2s)->notice.title == "Recovered");
  queue.Dismiss("info", now + 2s);
  CHECK_FALSE(queue.Tick(now + 9s).has_value());
}

void TestThreads() {
  rb_blitz::test::BeginCase("concurrent producers coalesce the same event");
  n::Queue queue;
  std::vector<std::thread> threads;
  for (int i = 0; i < 8; ++i) threads.emplace_back([&] {
    for (int j = 0; j < 100; ++j)
      queue.Post({"same", n::Level::kError, "Error", "Details"});
  });
  for (auto& thread : threads) thread.join();
  const auto now = n::Queue::Clock::now();
  CHECK_TRUE(queue.Tick(now).has_value());
  CHECK_FALSE(queue.Tick(now + 11s).has_value());
}

void TestCatalogue() {
  rb_blitz::test::BeginCase("catalogue surface gate, loading coalescence, failure and recovery");
  auto& queue = n::SharedQueue();
  s::ResetCatalogueStatus();
  queue.Clear();
  s::PublishCatalogueFetchState(s::CatalogueFetchState::kFailed, 0, 0, "HTTP 503");
  CHECK_FALSE(queue.Tick().has_value());
  s::NoteStoreSurface(s::StoreSurface::kFrontMenu);
  auto frame = queue.Tick();
  CHECK_TRUE(frame.has_value());
  CHECK_TRUE(frame->notice.level == n::Level::kError);
  CHECK_TRUE(frame->notice.key == "store.catalogue");
  s::PublishCatalogueFetchState(s::CatalogueFetchState::kFetching, 0, 0);
  CHECK_TRUE(queue.Tick()->notice.level == n::Level::kInfo);
  s::PublishCatalogueFetchState(s::CatalogueFetchState::kFetching, 2, 0);
  CHECK_TRUE(queue.Tick()->notice.description == "Loading the song catalogue...");
  s::PublishCatalogueFetchState(s::CatalogueFetchState::kReady, 3, 15);
  CHECK_FALSE(queue.Tick(n::Queue::Clock::now() + 1s).has_value());
  s::PublishCatalogueFetchState(s::CatalogueFetchState::kReady, 3, 15, "HTTP 503");
  CHECK_TRUE(queue.Tick()->notice.level == n::Level::kWarning);
  queue.Clear();
  s::ResetCatalogueStatus();
  s::NoteStoreSurface(s::StoreSurface::kFrontMenu);
  s::PublishCatalogueFetchState(s::CatalogueFetchState::kReady, 1, 0);
  CHECK_TRUE(queue.Tick()->notice.title == "No RhythmVerse songs found");
  queue.Clear();
}

void TestSearch() {
  rb_blitz::test::BeginCase("search outcomes survive keyboard close; stale responses stay silent");
  auto& queue = n::SharedQueue();
  queue.Clear();
  s::SearchCancel();
  s::StoreSettings settings;
  settings.enabled = true;
  s::PublishSettings(settings);
  s::SearchOpen();
  CHECK_FALSE(s::SearchEditingText().empty());
  CHECK_FALSE(queue.Tick().has_value());
  CHECK_FALSE(s::SearchSubmitQuery().started);
  CHECK_TRUE(queue.Tick()->notice.level == n::Level::kWarning);
  CHECK_TRUE(s::SearchEditingText().empty());
  queue.Clear();
  CHECK_TRUE(s::SearchSetText("test song"));
  auto submit = s::SearchSubmitQuery();
  CHECK_TRUE(submit.started);
  s::SearchClose();
  CHECK_TRUE(s::SearchEditingText().empty());
  CHECK_TRUE(s::SearchFail(submit.generation, "HTTP 503"));
  CHECK_TRUE(queue.Tick()->notice.level == n::Level::kError);
  CHECK_TRUE(s::SearchStatusText().empty());  // Old caption visibility cannot swallow the error.
  queue.Clear();
  s::SearchCancel();
  CHECK_FALSE(s::SearchFail(submit.generation, "late response"));
  CHECK_FALSE(queue.Tick().has_value());
  CHECK_TRUE(s::SearchSetText("test song"));
  submit = s::SearchSubmitQuery();
  CHECK_TRUE(submit.started);
  settings.instruments.guitar = !settings.instruments.guitar;
  s::PublishSettings(settings);
  CHECK_FALSE(s::SearchFail(submit.generation, "old filter's failure"));
  CHECK_FALSE(queue.Tick().has_value());
  s::SearchCancel();
  CHECK_TRUE(s::SearchSetText("test song"));
  submit = s::SearchSubmitQuery();
  CHECK_TRUE(submit.started);
  s::SongFile song;
  song.file_id = "test-song";
  song.gameformat = "rb3xbox";
  song.title = "Test Song";
  song.artist = "Test Artist";
  song.download_url = "/download_file/u/i/test_song_rb3con";
  song.difficulty.fill(2);
  s::ListingPage results;
  results.songs.push_back(song);
  CHECK_TRUE(s::SearchAccept(submit.generation, results));
  CHECK_TRUE(s::SearchCurrent().state == s::SearchState::kResults);
  CHECK_EQ(s::SearchOffers().size(), 1u);
  CHECK_FALSE(queue.Tick().has_value());
  s::SearchCancel();
  CHECK_TRUE(s::SearchSetText("test song"));
  submit = s::SearchSubmitQuery();
  CHECK_TRUE(submit.started);
  s::ListingPage empty;
  CHECK_TRUE(s::SearchAccept(submit.generation, empty));
  CHECK_TRUE(queue.Tick()->notice.title == "No search results");
  queue.Clear();
  s::SearchCancel();
}

void TestDownloadReminder() {
  namespace prompt = rb_blitz::ui::download_prompt;
  rb_blitz::test::BeginCase("download completion waits for a menu and survives an active hold");
  n::Queue queue;
  const auto now = n::Queue::Clock::now();
  CHECK_TRUE(queue.TryPost({"download", n::Level::kInfo, "Download complete", "Song", true, true}));
  CHECK_TRUE(queue.TryPost({"other", n::Level::kInfo, "Other", "Ordinary notice"}));
  CHECK_TRUE(queue.Tick(now, false)->notice.key == "other");
  CHECK_TRUE(queue.Tick(now + 7s, false) == std::nullopt);
  CHECK_TRUE(queue.Tick(now + 8s)->notice.refresh_action);
  CHECK_TRUE(queue.Tick(now + 14s, true, true)->notice.refresh_action);

  rb_blitz::test::BeginCase("Start taps pass through and three-second holds request refresh once");
  prompt::Hold hold;
  const prompt::Bounds action{.1f, .1f, .5f, .5f};
  hold.Context(1, true);
  hold.Visible(action);
  CHECK_FALSE(hold.Start(true, true, now));
  CHECK_TRUE(hold.Start(false, true, now + 200ms));
  CHECK_FALSE(hold.TakeRequest());
  CHECK_FALSE(hold.Start(true, true, now + 1s));
  CHECK_FALSE(hold.Start(true, true, now + 3999ms));
  CHECK_FALSE(hold.TakeRequest());
  CHECK_FALSE(hold.Start(true, true, now + 4s));
  CHECK_TRUE(hold.TakeRequest());
  CHECK_FALSE(hold.Start(false, true, now + 5s));
  CHECK_FALSE(hold.TakeRequest());

  rb_blitz::test::BeginCase("moving away or changing the menu cancels the refresh hold");
  CHECK_FALSE(hold.Pointer(prompt::PointerPhase::kDown, .8f, .8f, now));
  CHECK_TRUE(hold.Pointer(prompt::PointerPhase::kDown, .3f, .3f, now));
  CHECK_TRUE(hold.Progress(now + 1s).value_or(0) > 0.f);
  CHECK_TRUE(hold.Pointer(prompt::PointerPhase::kMove, .8f, .8f, now + 1s));
  CHECK_FALSE(hold.Progress(now + 4s).has_value());
  CHECK_TRUE(hold.Pointer(prompt::PointerPhase::kUp, .8f, .8f, now + 4s));
  CHECK_TRUE(hold.Pointer(prompt::PointerPhase::kDown, .3f, .3f, now));
  hold.Context(2, true);
  CHECK_FALSE(hold.Progress(now + 4s).has_value());
  CHECK_FALSE(hold.TakeRequest());
  CHECK_TRUE(hold.Pointer(prompt::PointerPhase::kUp, .3f, .3f, now + 4s));
  hold.Visible(action);
  CHECK_TRUE(hold.Pointer(prompt::PointerPhase::kDown, .3f, .3f, now));
  CHECK_TRUE(hold.Progress(now + 3s).value_or(0) == 1.f);
  CHECK_TRUE(hold.TakeRequest());
}

int main() {
  TestBannerPlacement();
  TestSnackbarPlacement();
  TestSnackbarClose();
  TestTiming();
  TestQueue();
  TestThreads();
  TestCatalogue();
  TestSearch();
  TestDownloadReminder();
  return rb_blitz::test::Finish();
}
