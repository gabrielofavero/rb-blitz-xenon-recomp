// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

struct PPCContext;

namespace rb_blitz::library::guest {

bool Query(PPCContext& ctx, uint8_t* base, std::string_view path, bool* result);
bool Read(std::string_view path, std::vector<std::string>* result);
std::string_view CardSongKey(std::string_view row);
unsigned FocusIndex();
bool PortraitActionEnabled(unsigned index);
bool PortraitSongHidden();
unsigned PortraitPromptActions();
bool Write(PPCContext& ctx, uint8_t* base, std::string_view path);

}  // namespace rb_blitz::library::guest
