// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include "ui/dtb_author.h"

namespace rb_blitz::ui::song_management {

inline constexpr char kSceneSource[] = "ui/store/gen/store_info.milo_xbox";
inline constexpr char kSceneRecord[] = "ui/store/gen/song_management.milo_xbox";
inline constexpr char kCardSceneSource[] = "ui/store/gen/store_details.milo_xbox";
inline constexpr char kCardSceneRecord[] = "ui/store/gen/song_management_card.milo_xbox";
inline constexpr char kCardPictureSource[] = "ui/song_select/gen/album_art.milo_xbox";
inline constexpr char kLibraryPanel[] = "rbbz_song_manage_panel";
inline constexpr char kStorePanel[] = "rbbz_store_manage_panel";

bool AddPanel(std::vector<dtb::Node>* roots, bool store, std::string* error);
bool EnsureLibrarySearch(std::vector<dtb::Node>* roots, std::string* error);
bool AddLibraryRoutes(std::vector<dtb::Node>* roots, bool landscape, std::string* error);

}  // namespace rb_blitz::ui::song_management
