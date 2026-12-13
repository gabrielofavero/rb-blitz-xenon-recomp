// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace rb_blitz::note_precision {

bool Configure(const std::vector<uint8_t>& source, std::string_view initial_mode, std::string* why);
bool Ready();
bool Queue(std::string_view mode, uint64_t revision);
void AcknowledgeFromGameplayPoll();

}  // namespace rb_blitz::note_precision
