// SPDX-License-Identifier: GPL-2.0-only
#include "check.h"
#include "ui/content_progress.h"

using namespace rb_blitz::content_progress;
using namespace rb_blitz::test;

int main() {
  BeginCase("empty, single, structured, mixed and large enumerators use their actual sizes");
  for (uint32_t total : {0u, 1u, 21u, 1423u, 100000u}) {
    Model model;
    model.Begin();
    model.StartEnumeration();
    for (uint32_t i = 0; i < total; ++i) {
      model.Enumerated(4, total, kSuccess);
      CHECK_EQ(model.Get().current, i + 1);
      CHECK_EQ(model.Get().total, total);
    }
    model.Enumerated(4, total, kNoMoreFiles);
    CHECK_EQ(model.Get().successful, total);
    CHECK_TRUE(model.Get().active());
    CHECK_EQ(model.Get().percent, total ? 45 : -1);
    model.Finalizing(); // metadata parsing/cache persistence are still pending
    CHECK_TRUE(model.Get().active());
    CHECK_TRUE(model.MenuReady());
    CHECK_EQ(model.Get().percent, 100);
    CHECK_FALSE(model.MenuReady());
    CHECK_FALSE(model.Get().active());
  }
  BeginCase("failed and pending calls never count as successful packages");
  Model model;
  model.Begin();
  model.StartEnumeration();
  model.Enumerated(4, 3, kPending);
  model.Enumerated(4, 3, 0x80070057);
  CHECK_EQ(model.Get().current, 0);
  CHECK_EQ(model.Get().successful, 0);
  CHECK_EQ(model.Get().failures, 1);
  model.Enumerated(4, 3, kSuccess);
  CHECK_EQ(model.Get().current, 1);
  model.Enumerated(4, 3, kNoMoreFiles);
  CHECK_EQ(model.Get().current, 1);
  CHECK_EQ(model.Get().percent, 15);
  BeginCase("each enumerator is a separate phase, including a reused handle");
  model.Enumerated(4, 2, kSuccess);
  CHECK_EQ(model.Get().batch, 2);
  CHECK_EQ(model.Get().current, 1);
  model.Enumerated(5, 100, kSuccess);
  CHECK_EQ(model.Get().batch, 3);
  CHECK_EQ(model.Get().current, 1);
  model.Enumerated(4, 2, kSuccess);
  CHECK_EQ(model.Get().batch, 2);
  CHECK_EQ(model.Get().current, 2);
  model.Enumerated(4, 2, kNoMoreFiles);
  CHECK_EQ(model.Get().current, 2);
  model.Enumerated(4, 2, kNoMoreFiles);
  CHECK_EQ(model.Get().batch, 2);
  model.MenuReady();
  BeginCase("a new attempt resets every count");
  model.Begin();
  CHECK_EQ(model.Get().attempt, 2);
  CHECK_EQ(model.Get().batch, 0);
  CHECK_EQ(model.Get().successful, 0);
  CHECK_EQ(model.Get().failures, 0);
  BeginCase("unknown totals never invent a percentage");
  model.StartEnumeration();
  model.Enumerated(6, 0, kSuccess);
  CHECK_EQ(model.Get().successful, 1);
  CHECK_EQ(model.Get().percent, -1);
  BeginCase("the bar's two numbers sum every batch, so parallel walks read as one count");
  model.Begin();
  model.StartEnumeration();
  model.Enumerated(4, 1402, kSuccess);
  model.Enumerated(5, 1402, kSuccess);
  model.Enumerated(4, 1402, kSuccess);
  CHECK_EQ(model.ItemsCounted(), 3u);
  CHECK_EQ(model.ItemsExpected(), 2804u);
  CHECK_EQ(model.Get().current, 2);  // the batch the last call belonged to
  CHECK_EQ(model.Get().total, 1402);
  BeginCase("a batch with no announced size adds no denominator");
  model.Enumerated(6, 0, kSuccess);
  CHECK_EQ(model.ItemsCounted(), 3u);
  CHECK_EQ(model.ItemsExpected(), 2804u);
  BeginCase("a new attempt zeroes the bar's numbers");
  model.Begin();
  CHECK_EQ(model.ItemsCounted(), 0u);
  CHECK_EQ(model.ItemsExpected(), 0u);

  BeginCase("a late enumerator cannot lower the display and unknown sizes can become known");
  model.StartEnumeration();
  model.Enumerated(4, 1, kSuccess);
  CHECK_EQ(model.Get().percent, 45);
  model.Enumerated(5, 0, kSuccess);
  model.Enumerated(5, 99, kSuccess);
  CHECK_EQ(model.ItemsCounted(), 3u);
  CHECK_EQ(model.ItemsExpected(), 100u);
  CHECK_EQ(model.Get().percent, 45);

  BeginCase("mounting has its own measured span, then finalization and graphics keep the fill");
  model.SetMountTotal(4);
  CHECK_EQ(model.Get().phase, Phase::kMounting);
  CHECK_EQ(model.Get().percent, 45);
  model.Mounted();
  model.Mounted();
  CHECK_EQ(model.Get().percent, 67);
  model.Enumerated(5, 99, kSuccess);
  CHECK_EQ(model.Get().phase, Phase::kMounting);
  CHECK_EQ(model.Get().percent, 67);
  model.SetMountTotal(2);
  CHECK_EQ(model.Get().percent, 67);
  model.Mounted();
  model.Mounted();
  model.Mounted();
  CHECK_EQ(model.Get().percent, 90);
  model.Finalizing();
  // The catalog can finish after native mounting. Its total is unknown.
  model.WaitingForSources(true);
  model.Enumerated(5, 99, kSuccess);
  CHECK_EQ(model.Get().phase, Phase::kIndexing);
  CHECK_EQ(model.Get().percent, 90);
  model.Graphics(0, 0);
  CHECK_EQ(model.Get().percent, 90);
  model.Graphics(10, 10);
  CHECK_EQ(model.Get().percent, 99);
  model.Graphics(0, 0);  // A failed/retried graphics generation has no new total.
  CHECK_EQ(model.Get().percent, 99);
  CHECK_TRUE(model.MenuReady());
  CHECK_EQ(model.Get().percent, 100);

  BeginCase("Back ends the attempt; a cached or empty retry can finish without a measured total");
  model.Begin();
  model.WaitingForSources(true);
  CHECK_EQ(model.Get().phase, Phase::kIndexing);
  model.StartEnumeration();
  model.Enumerated(2, 2, kSuccess);
  CHECK_TRUE(model.Abandon());
  model.Enumerated(2, 2, kSuccess);
  CHECK_FALSE(model.MenuReady());
  CHECK_EQ(model.Get().percent, 22);
  model.Begin();
  model.LoadingCache();
  CHECK_EQ(model.Get().phase, Phase::kLoadingCache);
  model.SetMountTotal(0);
  model.Graphics(0, 0);
  CHECK_EQ(model.Get().percent, -1);
  CHECK_TRUE(model.MenuReady());
  CHECK_EQ(model.Get().percent, 100);

  BeginCase("checking packages and scanning native songs advance the same bar");
  model.Begin();
  model.CheckingFiles(80, 100);
  CHECK_EQ(model.Get().phase, Phase::kCheckingFiles);
  CHECK_EQ(model.Get().percent, 8);
  model.WaitingForSources(false, 0, 500);
  CHECK_EQ(model.Get().phase, Phase::kScanning);
  CHECK_EQ(model.Get().percent, 10);
  model.WaitingForSources(false, 200, 500);
  CHECK_EQ(model.Get().scanned, 200u);
  CHECK_EQ(model.Get().scan_total, 500u);
  CHECK_EQ(model.Get().percent, 16);
  model.WaitingForSources(false);
  CHECK_EQ(model.Get().percent, 16);
  model.StartEnumeration();
  CHECK_EQ(model.Get().percent, 25);
  model.Enumerated(7, 2, kSuccess);
  CHECK_EQ(model.Get().percent, 35);
  return Finish();
}
