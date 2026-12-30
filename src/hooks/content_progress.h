// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <cstdint>
#include <string_view>
#include "ui/content_progress.h"

namespace rb_blitz::content_progress {
void Configure();
// Retire queued pacing writes and restore the player value before title unload.
void Close();
bool IsFramerateUncapped();
void ObserveDiscoveryGate(Phase phase, uint32_t scanned = 0, uint32_t scan_total = 0);
void ObserveGraphics(uint64_t current, uint64_t total);
bool ViewQuery(std::string_view path, uint32_t* answer);
// UIManager::Poll supplies the focused panel and transition state.
void ObserveScreen(std::string_view screen, std::string_view panel, std::string_view focus,
                   bool available);

// Timings of synchronous file calls, not the guest parser's CPU time.
struct IoObservation { int kind = 0; int64_t start_us = 0; uint32_t attempt = 0; };
IoObservation BeginIo(uint32_t handle, bool write);
void EndIo(IoObservation observation, uint32_t status);
}  // namespace rb_blitz::content_progress
