// SPDX-License-Identifier: GPL-2.0-only
#include "controller_schemes/schemes.h"
#include "assets/texture_codec.h"
#include "assets/input_font_atlas.h"
#include "assets/texture_override.h"
#include "ui/input_font_scene.h"

#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace fs = std::filesystem;
using namespace rb_blitz::controller_schemes;

static unsigned png_reads = 0;

static bool FakePng(const fs::path& path, Image* out, std::string* why) {
  ++png_reads;
  const auto name = path.filename().string();
  if (name == "corrupt.png") { *why = "corrupt PNG"; return false; }
  uint32_t w = 128, h = 128;
  if (name == "wide.png") { w = 64; h = 50; }
  if (name == "oversize.png") { w = 2049; h = 1; }
  if (name == "zero.png") { w = 0; h = 1; }
  *out = {w, h, std::vector<uint8_t>(size_t(w) * h * 4, 255)};
  return true;
}
static void Write(const fs::path& path, const std::string& contents) {
  fs::create_directories(path.parent_path());
  std::ofstream(path, std::ios::binary) << contents;
}
static void WriteHex(const fs::path& path, const std::string& hex) {
  std::string bytes;
  for (size_t i = 0; i < hex.size(); i += 2)
    bytes.push_back(char(std::stoi(hex.substr(i, 2), nullptr, 16)));
  Write(path, bytes);
}
static fs::path Package(const fs::path& root, const std::string& id,
                        const std::string& declarations) {
  const auto folder = root / id;
  fs::create_directories(folder);
  Write(folder / "scheme.toml", "schema_version = 1\nid = \"" + id +
      "\"\nname = \"Test\"\nkind = \"controller\"\n" + declarations);
  return folder;
}
static void Check(bool value, const char* message) {
  if (!value) { std::cerr << message << '\n'; std::abort(); }
}
int main() {
  {
    rb_blitz::assets::ControllerSchemeCompletion completion;
    const uint64_t first = completion.Request();
    completion.Selected(first, "one", 7);
    completion.Complete(6);
    Check(!completion.LatestApplied(), "layout acknowledged before its font revision");
    const uint64_t second = completion.Request();
    completion.Selected(first, "one", 7);  // stale GPU poll after a newer request
    completion.Complete(7);
    Check(!completion.LatestApplied(), "superseded layout was acknowledged");
    completion.Selected(second, "two", 8);
    completion.Complete(7);
    Check(!completion.LatestApplied(), "second layout acknowledged before font completion");
    const uint64_t third = completion.Request();
    completion.Selected(second, "two", 8);
    completion.Selected(third, "one", 9);  // A/B/A keeps the newest ticket
    completion.Complete(8);
    Check(!completion.LatestApplied(), "A/B/A acknowledged an old font result");
    completion.Complete(9);
    const auto applied = completion.LatestApplied();
    Check(applied && applied->ticket == third && applied->scheme == "one",
          "A/B/A failed to acknowledge the newest selected layout");
    const uint64_t fourth = completion.Request();
    completion.Selected(fourth, "retail", 0);
    completion.Complete(0);
    const auto retail = completion.LatestApplied();
    Check(retail && retail->ticket == fourth && retail->scheme == "retail",
          "layout without a font job did not acknowledge after invalidation");
  }
  const fs::path root = fs::temp_directory_path() / "rb_blitz_button_scheme_tests";
  std::error_code ec;
  fs::remove_all(root, ec);
  {
    const auto indexed = root / "indexed", indexed_user = root / "indexed-user";
    for (const std::string id : {"primary", "inactive"}) {
      const auto package = Package(indexed, id, "[buttons]\na_button = \"a.png\"\n");
      Write(package / "a.png", "PNG");
    }
    Write(indexed / "index.txt", "RBBLITZ_CONTROLLER_INDEX_1\nprimary\tTest\ninactive\tTest\n");
    png_reads = 0;
    const auto deferred = Discover(indexed, indexed_user, FakePng, nullptr, true);
    Check(deferred.schemes.size() == 2 && png_reads == 0,
          "bundled scheme index decoded inactive art during discovery");
    const auto* selected = deferred.Find("primary");
    Check(selected && selected->buttons.contains("a_button") && png_reads == 1 &&
              deferred.Find("primary") == selected && png_reads == 1,
          "indexed scheme was not loaded once on first use");

    const auto override = Package(indexed_user, "primary", "[buttons]\nb_button = \"b.png\"\n");
    Write(override / "b.png", "PNG");
    const auto shadowed = Discover(indexed, indexed_user, FakePng, nullptr, true);
    Check(shadowed.Find("primary") && shadowed.Find("primary")->buttons.contains("b_button"),
          "bundled scheme index hid a valid user override");

    Write(indexed / "index.txt", "RBBLITZ_CONTROLLER_INDEX_1\nprimary\tTest\n");
    png_reads = 0;
    const auto recovered = Discover(indexed, {}, FakePng, nullptr, true);
    Check(recovered.schemes.size() == 2 && png_reads == 2,
          "incomplete scheme index did not fall back to source discovery");
  }
  const auto install = root / "install", user = root / "user";
  auto one = Package(install, "one", "[buttons]\na_button = \"buttons/a.png\"\n");
  Write(one / "buttons/a.png", "PNG");
  Scheme scheme;
  std::string why;
  Check(LoadScheme(one, false, FakePng, &scheme, &why), "one-slot package rejected");
  Check(scheme.buttons.size() == 1 && scheme.Pad("xbox_0") == nullptr,
        "omitted slots were populated");
  Write(one / "extra.txt", "ignored");
  Check(LoadScheme(one, false, FakePng, &scheme, &why) && scheme.extra_files.size() == 1,
        "extra file was not reported");
#ifdef _WIN32
  // A packed install scheme must preserve the decoded pixels and metadata,
  // and a damaged cache must fall back to the authored source package.
  const auto cached_folder = Package(install, "cached", "[buttons]\na_button = \"a.png\"\n");
  fs::copy_file(fs::path(RBBLITZ_SOURCE_DIR) /
                    "assets/controller/meta-quest-2/buttons/a_button.png",
                cached_folder / "a.png", fs::copy_options::overwrite_existing);
  Scheme uncached;
  Check(LoadScheme(cached_folder, false, DecodePngWic, &uncached, &why),
        "real PNG package rejected before caching");
  const auto cache_path = cached_folder / "scheme.cache";
  Check(WriteSchemeCache(uncached, cache_path, &why), "scheme cache write failed");
  Scheme reloaded;
  Check(LoadSchemeCache(cached_folder, &reloaded, &why) && reloaded.from_cache &&
        reloaded.id == uncached.id &&
        reloaded.buttons.at("a_button").rgba == uncached.buttons.at("a_button").rgba,
        "scheme cache changed the decoded art");
  Check(Discover(install, user, FakePng).Find("cached")->from_cache,
        "install discovery ignored a valid packed scheme");
  fs::resize_file(cache_path, 12);
  auto corrupt_fallback = Discover(install, user, FakePng);
  Check(corrupt_fallback.Find("cached") && !corrupt_fallback.Find("cached")->from_cache,
        "damaged scheme cache did not fall back to source validation");
#endif
  const fs::path art = fs::path(RBBLITZ_SOURCE_DIR) / "assets/controller";
  struct Authored { const char* id; size_t inputs; size_t pads; };
  const Authored authored_packages[] = {
      {"xbox-series", 26, 4}, {"playstation-3", 25, 0},
      {"playstation-4", 26, 4},
      {"playstation-5", 27, 4}, {"nintendo-switch-joycon", 26, 4},
      {"nintendo-switch-pro-controller", 26, 4},
      {"nintendo-switch-2-joycon", 26, 4},
      {"nintendo-switch-2-pro-controller", 26, 4},
      {"steam-deck", 33, 4}, {"meta-quest-2", 19, 4},
      {"meta-quest-3", 19, 4}};
  for (const auto& [id, inputs, pads] : authored_packages) {
    Check(LoadScheme(art / id, false, FakePng, &scheme, &why),
          "authored v2 controller rejected");
    Check(scheme.schema_version == 2 && scheme.id == id &&
          scheme.inputs.size() == inputs && scheme.pads.size() == pads &&
          scheme.calibration_pairs.size() == inputs &&
          scheme.InputFor("pad:a") &&
          (scheme.Pad("xbox_0") != nullptr || scheme.use_retail_ps_pads),
          "authored v2 lookup wrong");
    if (std::string(id) == "playstation-3")
      Check(scheme.use_retail_ps_pads && scheme.pads.empty() &&
            scheme.InputFor("pad:back") &&
            scheme.InputFor("pad:back")->slot == "back_button",
            "PlayStation 3 retail PS pad source missing");
    if (std::string(id) == "playstation-4" || std::string(id) == "playstation-5") {
      Check(scheme.pads.size() == 4 &&
            scheme.declared_files.size() == scheme.inputs.size() * 3 + 4,
            "PlayStation pad declaration count wrong");
      Check(scheme.InputFor("pad:back") && scheme.InputFor("pad:back")->id == "share" &&
            scheme.InputFor("pad:back")->slot == "back_button" &&
            scheme.InputFor("sdl:button:touchpad") &&
            scheme.InputFor("sdl:button:touchpad")->id == "back_button",
            "PlayStation Share/Create and touchpad sources conflated");
      if (std::string(id) == "playstation-5")
        Check(scheme.InputFor("sdl:button:misc1") &&
              scheme.InputFor("sdl:button:misc1")->id == "microphone",
              "PS5 microphone source art missing");
      for (int pad_index = 0; pad_index < 4; ++pad_index) {
        const auto suffix = std::to_string(pad_index);
        Check(scheme.Pad("xbox_" + suffix) && !scheme.Pad("ps_" + suffix),
              "PlayStation pad should replace Xbox preset slots only");
      }
    }
    if (std::string(id).starts_with("nintendo-switch")) {
      for (const char* face : {"a", "b", "x", "y"}) {
        const auto* image = scheme.InputFor(std::string("pad:") + face);
        Check(image && image->id == std::string(face) + "_button" &&
              image->slot == image->id, "Nintendo face source lost its positional slot");
      }
      Check(scheme.InputFor("sdl:button:misc1") &&
            scheme.InputFor("sdl:button:misc1")->id == "capture",
            "Nintendo capture source art missing");
    }
    if (std::string(id) == "steam-deck") {
      for (const char* source : {"misc1", "misc2", "touchpad", "left_paddle1",
                                 "left_paddle2", "right_paddle1", "right_paddle2"})
        Check(scheme.InputFor(std::string("sdl:button:") + source),
              "Deck extra source art missing");
      Check(scheme.InputFor("pad:back") && scheme.InputFor("pad:back")->id == "inventory" &&
            scheme.InputFor("pad:back", "abstract") &&
            scheme.InputFor("pad:back", "abstract")->id == "back_button",
            "Deck Back source variant wrong");
    }
    if (std::string(id).starts_with("meta-quest"))
      Check(!scheme.InputFor("pad:back") && !scheme.InputFor("pad:dpad_up") &&
            scheme.InputFor("pad:left_shoulder") &&
            scheme.InputFor("pad:left_shoulder")->id == "left_grip",
            "Quest source inventory wrong");
  }
  Check(!LoadScheme(art / "keyboard-mouse", true, FakePng, &scheme, &why),
        "internal keyboard became selectable");
  Check(LoadInternalKeyboard(art / "keyboard-mouse", FakePng, &scheme, &why),
        "internal keyboard rejected");
  Check(scheme.inputs.size() == 97 && scheme.calibration_pairs.size() == 97 &&
        scheme.declared_files.size() == 97 * 3 &&
        scheme.InputFor("key:Return") && scheme.InputFor("key:KP Enter") &&
        scheme.InputFor("key:MediaTrackNext") &&
        scheme.InputFor("key:MediaTrackPrevious") &&
        scheme.InputFor("key:MediaPlayPause") &&
        scheme.InputFor("mouse:left") && scheme.InputFor("mouse:wheel_up") &&
        scheme.InputFor("mouse:wheel_down") && scheme.extra_files.size() == 3 &&
        scheme.InputFor("key:8", {}, "shift") &&
        scheme.InputFor("key:8", {}, "shift")->id == "asterisk",
        "internal keyboard manifest or declared-file audit wrong");
#ifdef _WIN32
  {
    const auto* enter = scheme.InputFor("key:Return");
    Check(enter && scheme.calibration_pairs.contains(enter->id),
          "keyboard Confirm calibration pair missing");
    Image released, pressed;
    Check(LoadCalibrationImage(scheme, *enter, false, DecodePngWic, &released, &why) &&
          LoadCalibrationImage(scheme, *enter, true, DecodePngWic, &pressed, &why),
          "keyboard calibration PNG pair could not be decoded");
    const auto first = ComposeCalibration(released);
    const auto second = ComposeCalibration(pressed);
    Check(first.size() == 5 && second.size() == 5 &&
          first[0].size() == 256 * 256 && first[0] != second[0],
          "pressed and released calibration mip chains were not distinct");
  }
#endif
  Check(!LoadScheme(art / "touch", false, FakePng, &scheme, &why) &&
        !LoadScheme(art / "touch", true, FakePng, &scheme, &why) &&
        !LoadInternalKeyboard(art / "touch", FakePng, &scheme, &why),
        "internal touch became selectable or loaded as keyboard art");
  Check(LoadInternalTouch(art / "touch", FakePng, &scheme, &why),
        "internal touch rejected");
  Check(scheme.kind == "touch" && scheme.inputs.size() == 3 &&
        scheme.declared_files.size() == 5 && scheme.extra_files.empty() &&
        scheme.InputFor("touch:tap") && scheme.InputFor("touch:swipe_left") &&
        scheme.InputFor("touch:swipe_right") && scheme.calibration_pairs.size() == 1 &&
        scheme.calibration_pairs.contains("tap"),
        "touch inventory must contain three gestures and only tap calibration");
  const auto touch_folder = root / "touch";
  fs::copy(art / "touch", touch_folder, fs::copy_options::recursive);
  Check(LoadInternalTouch(touch_folder, FakePng, &scheme, &why),
        "copied touch package rejected");
#ifdef _WIN32
  Check(WriteSchemeCache(scheme, touch_folder / "scheme.cache", &why),
        "touch cache write failed");
  Scheme cached_touch;
  Check(LoadSchemeCache(touch_folder, &cached_touch, &why) && cached_touch.from_cache &&
        cached_touch.kind == "touch" && cached_touch.InputFor("touch:tap") &&
        cached_touch.calibration_pairs == scheme.calibration_pairs,
        "touch cache changed gesture or calibration metadata");
#endif
  const auto touch_registry = Discover(install, user, FakePng);
  Check(touch_registry.has_touch &&
        touch_registry.touch.InputFor("touch:tap") && !touch_registry.Find("touch"),
        "touch discovery must load internal art without making it selectable");
  fs::copy(touch_folder, install / "touch", fs::copy_options::recursive);
  Check(!Discover(install, user, FakePng).Find("touch"),
        "cached touch art became a selectable controller layout");
#ifdef _WIN32
  Check(touch_registry.touch.from_cache, "touch discovery ignored the installed cache");
  {
    const auto* tap = scheme.InputFor("touch:tap");
    Image released, pressed;
    Check(LoadCalibrationImage(scheme, *tap, false, DecodePngWic, &released, &why) &&
          LoadCalibrationImage(scheme, *tap, true, DecodePngWic, &pressed, &why),
          "tap calibration pair could not be decoded");
    const auto first = ComposeCalibration(released);
    const auto second = ComposeCalibration(pressed);
    Check(first.size() == 5 && second.size() == 5 &&
          first[0].size() == 256 * 256 && first[0] != second[0],
          "tap calibration frames must produce distinct five-level BC3 mip chains");
  }
#endif
  fs::remove(touch_folder / "scheme.cache");
  const std::string touch_manifest = "schema_version = 2\nid = \"touch\"\n"
      "name = \"Touch\"\nkind = \"touch\"\n[[input]]\nid = \"tap\"\nfile = \"tap.png\"\n";
  for (const char* source : {"pad:a", "mouse:left", "key:Return", "touch:unknown"}) {
    Write(touch_folder / "scheme.toml", touch_manifest + "source = \"" + source + "\"\n");
    Check(!LoadInternalTouch(touch_folder, FakePng, &scheme, &why),
          "touch scheme accepted a non-gesture or unknown source");
  }
  const auto v2 = root / "v2";
  fs::create_directories(v2);
  Write(v2 / "scheme.toml", "schema_version = 2\nid = \"v2\"\nname = \"V2\"\n"
      "kind = \"controller\"\n[[input]]\nid = \"a\"\nfile = \"a.png\"\n"
      "source = \"pad:a\"\nslot = \"a_button\"\n"
      "[[input]]\nid = \"a-alt\"\nfile = \"alt.png\"\n"
      "source = \"pad:a\"\nvariant = \"alternate\"\n");
  Write(v2 / "a.png", "PNG");
  Write(v2 / "alt.png", "PNG");
  Check(LoadScheme(v2, false, FakePng, &scheme, &why) &&
        scheme.declared_files.size() == 2 && scheme.InputFor("pad:a") &&
        scheme.InputFor("pad:a", "alternate") &&
        scheme.InputFor("pad:a")->id == "a" &&
        scheme.InputFor("pad:a", "alternate")->id == "a-alt",
        "v2 source variant/modifier lookup wrong");
  for (const char* reserved_source : {"pad:guide", "sdl:button:guide",
                                       "sdl:button:home", "sdl:button:steam",
                                       "sdl:button:power"}) {
    Write(v2 / "scheme.toml", "schema_version = 2\nid = \"v2\"\nname = \"V2\"\n"
        "kind = \"controller\"\n[[input]]\nid = \"reserved\"\nfile = \"a.png\"\n"
        "source = \"" + std::string(reserved_source) + "\"\n");
    Check(!LoadScheme(v2, false, FakePng, &scheme, &why),
          "reserved controller source accepted");
  }
  Write(v2 / "a.png", "");
  fs::remove(v2 / "a.png");
  Check(!LoadScheme(v2, false, FakePng, &scheme, &why), "v2 missing file accepted");
  Check(!LoadScheme(Package(install, "keyboard", "[buttons]\na_button = \"a.png\"\n"),
                    false, FakePng, &scheme, &why), "keyboard package accepted");
  auto pad = Package(install, "pads", "[controller]\nfile = \"pads/shared.png\"\n"
      "[controller.slots]\nps_1 = \"pads/specific.png\"\n");
  Write(pad / "pads/shared.png", "PNG"); Write(pad / "pads/specific.png", "PNG");
  Check(LoadScheme(pad, false, FakePng, &scheme, &why), "pad-only package rejected");
  Check(scheme.Pad("ps_0") == &scheme.shared_pad && scheme.Pad("ps_1") == &scheme.pads.at("ps_1"),
        "specific pad did not override shared pad");
  auto pad_levels = ComposePad(*scheme.Pad("ps_1"), 7);
  Check(pad_levels.size() == 7 && pad_levels.front().size() == 1024 * 1024 &&
        pad_levels.back().size() == 16 * 16, "pad BC3 mip chain wrong");
  Image icons{1024, 512, std::vector<uint8_t>(1024 * 512 * 4, 255)};
  auto icon_levels = ComposeIcons(icons, 11);
  Check(icon_levels.size() == 11 && icon_levels.front().size() == 1024 * 512 &&
        icon_levels.back().size() == 16, "extra icons BC3 mip chain wrong");
  auto invalid = Package(install, "invalid", "[buttons]\nno_such_slot = \"a.png\"\n");
  Check(!LoadScheme(invalid, false, FakePng, &scheme, &why), "unknown slot accepted");
  invalid = Package(install, "invalid", "[buttons]\na_button = \"missing.png\"\n");
  Check(!LoadScheme(invalid, false, FakePng, &scheme, &why), "missing image accepted");
  Write(invalid / "bad.png", "PNG");
  invalid = Package(install, "invalid", "[buttons]\na_button = \"bad.png\"\n"
      "b_button = \"bad.png\"\n");
  Check(!LoadScheme(invalid, false, FakePng, &scheme, &why), "duplicate image path accepted");
  Write(invalid / "oversize.png", "PNG");
  invalid = Package(install, "invalid", "[buttons]\na_button = \"oversize.png\"\n");
  Check(!LoadScheme(invalid, false, FakePng, &scheme, &why), "oversized pixels accepted");
  Write(invalid / "corrupt.png", "PNG");
  invalid = Package(install, "invalid", "[buttons]\na_button = \"corrupt.png\"\n");
  Check(!LoadScheme(invalid, false, FakePng, &scheme, &why), "corrupt image accepted");
  invalid = Package(install, "invalid", "kind = \"keyboard\"\n[buttons]\na_button = \"bad.png\"\n");
  Check(!LoadScheme(invalid, false, FakePng, &scheme, &why), "keyboard kind accepted");
  invalid = Package(install, "invalid", "[buttons]\na_button = \"../outside.png\"\n");
  Check(!LoadScheme(invalid, false, FakePng, &scheme, &why), "traversal accepted");
  Write(invalid / "zero.png", "PNG");
  invalid = Package(install, "invalid", "[buttons]\na_button = \"zero.png\"\n");
  Check(!LoadScheme(invalid, false, FakePng, &scheme, &why), "zero-size image accepted");
  Write(invalid / "scheme.toml", "schema_version = \"1\"\nid = \"invalid\"\n"
      "name = \"Test\"\nkind = \"controller\"\n[buttons]\na_button = \"zero.png\"\n");
  Check(!LoadScheme(invalid, false, FakePng, &scheme, &why), "quoted schema version accepted");
  auto authored = Package(install, "xbox-series", "[buttons]\na_button = \"a.png\"\n");
  Write(authored / "a.png", "PNG");
  auto customized = Package(user, "xbox-series", "[buttons]\na_button = \"a.png\"\n");
  Write(customized / "a.png", "PNG");
  Check(LoadScheme(customized, false, FakePng, &scheme, &why),
        "custom package with authored family id rejected");
  auto discovered = Discover(install, user, FakePng);
  Check(discovered.Find("xbox-series") &&
        discovered.Find("xbox-series")->folder == customized &&
        discovered.shadowed.size() == 1, "user package did not shadow authored package");
  auto reserved = Package(user, "retail", "[buttons]\na_button = \"a.png\"\n");
  Write(reserved / "a.png", "PNG");
  Check(!LoadScheme(reserved, false, FakePng, &scheme, &why), "reserved retail id accepted");
#ifdef _WIN32
  const fs::path rgba_file = root / "rgba.png", rgb_file = root / "rgb.png";
  WriteHex(rgba_file, "89504e470d0a1a0a0000000d4948445200000001000000010806000000"
                      "1f15c4890000000d49444154789c63f8cfc0c00000040101004706cade"
                      "0000000049454e44ae426082");
  WriteHex(rgb_file, "89504e470d0a1a0a0000000d4948445200000001000000010802000000"
                     "907753de0000000c49444154789c63f8cfc0000003010100c9fe92ef"
                     "0000000049454e44ae426082");
  Image decoded_png;
  Check(DecodePngWic(rgba_file, &decoded_png, &why) && decoded_png.width == 1 &&
        decoded_png.height == 1 && decoded_png.rgba.size() == 4, "RGBA PNG rejected");
  Check(!DecodePngWic(rgb_file, &decoded_png, &why), "RGB PNG accepted without alpha");
#endif

  Image square{128, 128, std::vector<uint8_t>(128 * 128 * 4, 255)};
  Image fitted = Fit(square, 32, 32);
  Check(fitted.width == 32 && fitted.height == 32 && fitted.rgba.front() == 255,
        "square fit wrong");
  Image wide{64, 50, std::vector<uint8_t>(64 * 50 * 4, 255)};
  fitted = Fit(wide, 32, 32);
  Check(fitted.rgba[3] == 0 && fitted.rgba[(size_t(3) * 32 + 16) * 4 + 3] == 255 &&
        fitted.rgba[(size_t(29) * 32 + 16) * 4 + 3] == 0, "wide fit/centering wrong");

  // Original sheet is synthetic: this checks exact BC3 preservation without game art.
  std::vector<uint8_t> original_rgba(512 * 512 * 4, 0);
  for (size_t i = 0; i < original_rgba.size(); i += 4) {
    original_rgba[i] = 17; original_rgba[i + 1] = 35;
    original_rgba[i + 2] = 51; original_rgba[i + 3] = 255;
  }
  std::vector<uint8_t> blocks;
  rb_blitz::assets::EncodeDxt5(original_rgba.data(), 512, 512, &blocks);
  Scheme one_slot; one_slot.buttons["a_button"] = {128, 128, std::vector<uint8_t>(128 * 128 * 4)};
  std::vector<std::vector<uint8_t>> composed;
  Check(ComposeButtons({blocks}, one_slot, &composed), "button composition failed");
  const size_t far_block = (size_t(100) * 128 + 100) * 16;
  Check(std::equal(blocks.begin() + far_block, blocks.begin() + far_block + 16,
                   composed[0].begin() + far_block), "untouched BC3 block changed");
  std::vector<uint8_t> decoded(512 * 512 * 4);
  rb_blitz::assets::DecodeDxt5(composed[0].data(), 512, 512, decoded.data());
  Check(decoded[(size_t(40) * 512 + 40) * 4 + 3] == 0,
        "transparent replacement leaked old glyph");
  Check(decoded[(size_t(82) * 512 + 40) * 4 + 3] == 0,
        "retail art just outside the UV rectangle was not cleared");
  Check(decoded[(size_t(200) * 512 + 200) * 4 + 3] == 255,
        "omitted glyph changed");

  // The retail texture keeps the 32-pixel band as a compatibility fallback.
  std::vector<uint8_t> font_chain;
  for (uint32_t mip = 0; mip < rb_blitz::ui::input_font::kMipCount; ++mip) {
    const uint32_t dim = rb_blitz::ui::input_font::kRetailAtlasSize >> mip;
    std::vector<uint8_t> blank(size_t(dim) * dim * 4, 0);
    std::vector<uint8_t> level;
    rb_blitz::assets::EncodeDxt5(blank.data(), dim, dim, &level);
    font_chain.insert(font_chain.end(), level.begin(), level.end());
  }
  rb_blitz::input::icons::Icon key_icon;
  key_icon.art = rb_blitz::input::icons::Art::kBuiltIn;
  key_icon.width = key_icon.height = 16;
  key_icon.rgba.resize(16 * 16 * 4, 255);
  std::vector<std::vector<uint8_t>> font_levels;
  Check(rb_blitz::assets::input_font_atlas::Compose(
      font_chain, blocks, nullptr, {key_icon}, &font_levels),
      "mapping font composition failed");
  Check(font_levels.size() == rb_blitz::ui::input_font::kMipCount &&
        font_levels[0].size() == 1024 * 1024 &&
        font_levels[rb_blitz::ui::input_font::kMipCount - 1].size() == 16 * 16,
        "mapping font mip chain wrong");
  std::vector<uint8_t> decoded_font(1024 * 1024 * 4);
  rb_blitz::assets::DecodeDxt5(font_levels[0].data(), 1024, 1024, decoded_font.data());
  namespace font = rb_blitz::ui::input_font;
  auto atlas_pixel = [](uint32_t index, uint32_t dx, uint32_t dy) {
    return (size_t(font::IconY(index) + dy) * font::kAtlasSize +
            font::IconX(index) + dx) * 4;
  };
  Check(decoded_font[atlas_pixel(0, 16, 16) + 3] > 200,
        "mapping icon was not drawn in the icon atlas cell");
  Check(decoded_font[(size_t(500) * font::kAtlasSize + 32) * 4 + 3] == 0,
        "unused icon atlas area is not transparent");

  // The private texture uses all 1024 pixels and must keep its first and last
  // slots inside separate 68-pixel cells, including transparent padding.
  std::vector<rb_blitz::input::icons::Icon> private_page(font::kAtlasIconCount, key_icon);
  Check(rb_blitz::assets::input_font_atlas::ComposePrivate(
      blocks, nullptr, private_page, &font_levels), "private font composition failed");
  Check(font_levels.size() == font::kMipCount &&
        font_levels[0].size() == size_t(font::kAtlasSize) * font::kAtlasSize,
        "private font mip chain wrong");
  rb_blitz::assets::DecodeDxt5(font_levels[0].data(), 1024, 1024, decoded_font.data());
  for (uint32_t index : {0u, font::kIconCount - 1}) {
    const uint32_t x = font::PrivateIconX(index), y = font::PrivateIconY(index);
    Check(decoded_font[(size_t(y + 32) * 1024 + x + 32) * 4 + 3] > 200,
          "private icon missing from its cell");
    Check(decoded_font[(size_t(y + 32) * 1024 + x - 1) * 4 + 3] == 0,
          "private icon crossed cell padding");
  }
  for (uint32_t index = font::kLoadingOverdriveFirstTile; index < font::kAtlasIconCount; ++index) {
    const uint32_t x = font::PrivateIconX(index), y = font::PrivateIconY(index);
    const auto alpha = [&](uint32_t dx, uint32_t dy) {
      return decoded_font[(size_t(y + dy) * font::kAtlasSize + x + dx) * 4 + 3];
    };
    Check(alpha(font::kLoadingOverdriveWidth / 2,
                font::kLoadingOverdriveArtTop + font::kLoadingOverdriveArtSize / 2) > 200,
          "loading Power-up artwork missing from its inline glyph");
    Check(alpha(font::kLoadingOverdriveWidth + 2, 16) == 0 && alpha(16, 60) == 0,
          "loading Power-up artwork exceeds its inline bounds");
  }

  rb_blitz::input::icons::Icon source_image;
  source_image.art = rb_blitz::input::icons::Art::kPackageImage;
  source_image.width = source_image.height = 16;
  source_image.rgba.resize(16 * 16 * 4, 255);
  for (size_t i = 0; i < source_image.rgba.size(); i += 4) {
    source_image.rgba[i] = 255;
    source_image.rgba[i + 1] = 0;
    source_image.rgba[i + 2] = 0;
  }
  Check(rb_blitz::assets::input_font_atlas::Compose(
      font_chain, blocks, nullptr, {source_image}, &font_levels),
      "source-keyed image without an atlas slot was rejected");
  rb_blitz::assets::DecodeDxt5(font_levels[0].data(), 1024, 1024, decoded_font.data());
  const size_t source_pixel = atlas_pixel(0, 16, 16);
  Check(decoded_font[source_pixel] > 200 && decoded_font[source_pixel + 1] < 50 &&
        decoded_font[source_pixel + 2] < 50,
        "source-keyed image lost its own color in the mapping font");

  auto enter_image = source_image;
  enter_image.source.kind = rb_blitz::profile::remap::SourceKind::kKey;
  enter_image.source.name = "Return";
  enter_image.legend = "Enter";
  std::vector<rb_blitz::input::icons::Icon> enter_page(102, key_icon);
  enter_page[0] = enter_page[101] = enter_image;
  Check(rb_blitz::assets::input_font_atlas::Compose(
      font_chain, blocks, nullptr, enter_page, &font_levels),
      "keyboard package image composition failed");
  rb_blitz::assets::DecodeDxt5(font_levels[0].data(), 1024, 1024, decoded_font.data());
  for (uint32_t index : {0u, 101u}) {
    const size_t pixel = atlas_pixel(index, font::IconSize(index) / 2,
                                     font::IconSize(index) / 2);
    Check(decoded_font[pixel] > 200 && decoded_font[pixel + 1] < 50 &&
          decoded_font[pixel + 2] < 50,
          "keyboard package image was replaced in the mapping or footer font");
  }

  // Transparent black source pixels must not darken a reduced white keycap edge.
  rb_blitz::input::icons::Icon antialias_icon = source_image;
  antialias_icon.width = antialias_icon.height = 192;
  antialias_icon.rgba.assign(192 * 192 * 4, 0);
  for (uint32_t y = 0; y < 192; ++y)
    for (uint32_t x = 0; x < 95; ++x) {
      auto* pixel = antialias_icon.rgba.data() + (size_t(y) * 192 + x) * 4;
      pixel[0] = pixel[1] = pixel[2] = pixel[3] = 255;
    }
  Check(rb_blitz::assets::input_font_atlas::Compose(
      font_chain, blocks, nullptr, {antialias_icon}, &font_levels),
      "antialiased keycap composition failed");
  rb_blitz::assets::DecodeDxt5(font_levels[0].data(), 1024, 1024, decoded_font.data());
  bool clean_edge = false;
  for (uint32_t x = 12; x < 20; ++x) {
    const size_t edge = atlas_pixel(0, x, 16);
    clean_edge |= decoded_font[edge + 3] > 20 &&
                  decoded_font[edge + 3] < 235 && decoded_font[edge] > 170;
  }
  Check(clean_edge,
        "transparent source RGB darkened a reduced keycap edge");

  // The measured font UV rectangle for A ends at y=80, while the installed
  // circle still has antialiased pixels at y=82. Atlas composition needs the
  // full 85-square retail cell so that lower arc is never amputated.
  std::vector<uint8_t> edge_rgba(512 * 512 * 4, 0);
  for (uint32_t y = 80; y <= 82; ++y)
    for (uint32_t x = 36; x <= 44; ++x) {
      const size_t p = (size_t(y) * 512 + x) * 4;
      edge_rgba[p] = 60; edge_rgba[p + 1] = 190;
      edge_rgba[p + 2] = 70; edge_rgba[p + 3] = 255;
    }
  std::vector<uint8_t> edge_blocks;
  rb_blitz::assets::EncodeDxt5(edge_rgba.data(), 512, 512, &edge_blocks);
  rb_blitz::input::icons::Icon retail_a;
  retail_a.art = rb_blitz::input::icons::Art::kSchemeSlot;
  retail_a.slot = "a_button";
  Check(rb_blitz::assets::input_font_atlas::Compose(
      font_chain, edge_blocks, nullptr, {retail_a}, &font_levels),
      "retail mapping glyph composition failed");
  rb_blitz::assets::DecodeDxt5(font_levels[0].data(), 1024, 1024, decoded_font.data());
  Check(decoded_font[atlas_pixel(0, 16, 30) + 3] > 100,
        "retail A lower arc was cropped from the mapping glyph");

  // RndFont samples each copied scene's complete 36-pixel cell. All 180 tiles
  // must retain transparent gutters at the original resolution.
  std::vector<rb_blitz::input::icons::Icon> full_page(
      rb_blitz::ui::input_font::kIconCount, key_icon);
  Check(rb_blitz::assets::input_font_atlas::Compose(
      font_chain, blocks, nullptr, full_page, &font_levels), "full mapping atlas failed");
  rb_blitz::assets::DecodeDxt5(font_levels[0].data(), 1024, 1024, decoded_font.data());
  std::vector<uint8_t> retail_chain;
  for (uint32_t mip = 0; mip < font::kMipCount; ++mip) {
    const uint32_t dim = font::kRetailAtlasSize >> mip;
    std::vector<uint8_t> blank(size_t(dim) * dim * 4);
    std::vector<uint8_t> level;
    rb_blitz::assets::EncodeDxt5(blank.data(), dim, dim, &level);
    level[0] ^= 0x5A;  // A retail text block that the fallback must preserve.
    retail_chain.insert(retail_chain.end(), level.begin(), level.end());
  }
  std::vector<std::vector<uint8_t>> retail_levels;
  Check(rb_blitz::assets::input_font_atlas::ComposeRetail(
      retail_chain, font_levels, &retail_levels), "retail font fallback failed");
  Check(retail_levels.size() == font::kMipCount, "retail font mip count wrong");
  size_t retail_offset = 0;
  for (uint32_t mip = 0; mip < font::kMipCount; ++mip) {
    const size_t dim = font::kRetailAtlasSize >> mip;
    const size_t preserved = dim * (font::kIconTop >> mip);
    Check(std::equal(retail_chain.begin() + retail_offset,
                     retail_chain.begin() + retail_offset + preserved,
                     retail_levels[mip].begin()),
          "retail fallback changed original text blocks");
    retail_offset += dim * dim;
  }
  std::vector<uint8_t> retail_decoded(1024 * 1024 * 4);
  rb_blitz::assets::DecodeDxt5(retail_levels[0].data(), 1024, 1024,
                               retail_decoded.data());
  for (uint32_t index : {0u, font::kHintFirst}) {
    const uint32_t x = font::IconX(index) + font::IconSize(index) / 2;
    const uint32_t y = font::IconY(index) + font::IconSize(index) / 2;
    Check(retail_decoded[(size_t(y) * 1024 + x) * 4 + 3] > 200,
          "retail fallback did not align with private font UVs");
  }
  for (uint32_t i = 0; i < rb_blitz::ui::input_font::kIconCount; ++i) {
    const uint32_t size = font::IconSize(i);
    const uint32_t x = font::IconX(i) + size / 2;
    const uint32_t cell_y = font::IconY(i) - font::kIconInsetY;
    auto alpha = [&](uint32_t dy) {
      return decoded_font[(size_t(cell_y + dy) * font::kAtlasSize + x) * 4 + 3];
    };
    Check(alpha(0) == 0 && alpha(font::kIconInsetY - 1) == 0 &&
          alpha(font::kIconRowStride - 2) == 0 && alpha(font::kIconRowStride - 1) == 0,
          "neighbor icon leaks into the font's fixed-height sampling window");
    Check(alpha(font::kIconInsetY) > 200 &&
          alpha(font::kIconInsetY + size - 1) > 200,
          "icon is not centered in its font cell");
    const uint32_t left = font::IconX(i) - font::kIconInsetX;
    Check(decoded_font[(size_t(cell_y + font::kIconRowStride / 2) * font::kAtlasSize + left) * 4 + 3] == 0 &&
          decoded_font[(size_t(cell_y + font::kIconRowStride / 2) * font::kAtlasSize + left + font::kIconRowStride - 1) * 4 + 3] == 0,
          "adjacent icons have no transparent sampling gutter");
  }
  std::vector<rb_blitz::input::icons::Icon> above_old_limit(46, key_icon);
  above_old_limit.back() = source_image;
  Check(rb_blitz::assets::input_font_atlas::Compose(
      font_chain, blocks, nullptr, above_old_limit, &font_levels),
      "the 46th image did not fit the mapping atlas");
  rb_blitz::assets::DecodeDxt5(font_levels[0].data(), 1024, 1024, decoded_font.data());
  const size_t forty_sixth = atlas_pixel(45, 16, 16);
  Check(decoded_font[forty_sixth] > 200 && decoded_font[forty_sixth + 1] < 50 &&
        decoded_font[forty_sixth + 2] < 50,
        "the 46th source image was replaced by an earlier tile");

  // The P1 callback presents tiled, 8-in-16-endian guest bytes. The inverse
  // must recover the exact canonical BC3 blocks the composer just used.
  std::vector<uint8_t> tiled(blocks.size());
  for (uint32_t y = 0; y < 128; ++y) {
    for (uint32_t x = 0; x < 128; ++x) {
      const uint32_t macro = ((x >> 5) + (y >> 5) * 4) << 11;
      const uint32_t micro = ((x & 7) + ((y & 14) << 2)) << 4;
      const uint32_t offset = macro + ((micro & ~15u) << 1) + (micro & 15u) + ((y & 1) << 4);
      const uint32_t target = ((offset & ~511u) << 3) + ((y & 16) << 7) +
          ((offset & 448) << 2) + (((((y & 8) >> 2) + (x >> 3)) & 3) << 6) + (offset & 63);
      std::copy_n(blocks.data() + (size_t(y) * 128 + x) * 16, 16, tiled.data() + target);
      rb_blitz::assets::SwapSixteenBitWords(tiled.data() + target, 16);
    }
  }
  std::vector<uint8_t> canonical;
  Check(UntileBc3Base(tiled.data(), tiled.size(), 512, true, 1, &canonical) &&
        canonical == blocks, "tiled endian-swapped BC3 did not round-trip");
  Check(FirstBc3BaseDifference(tiled, 512, true, 1, blocks) == blocks.size(),
        "allocation-free probe did not match tiled BC3");
  tiled[9] ^= 1;
  Check(FirstBc3BaseDifference(tiled, 512, true, 1, blocks) == 8,
        "allocation-free probe did not report the first canonical mismatch");
  Check(!FirstBc3BaseDifference(std::span(tiled).first(16), 512, true, 1, blocks),
        "allocation-free probe accepted a truncated base");
  const std::vector<uint8_t> partial_tile(132 * 132, 1);
  Check(!FirstBc3BaseDifference(partial_tile, 132, true, 0, blocks),
        "early mismatch concealed missing partial-tile padding");
  Check(FirstBc3BaseDifference(blocks, 512, false, 0, blocks) == blocks.size(),
        "allocation-free probe did not match linear BC3");

  auto shadow = Package(user, "one", "[buttons]\na_button = \"a.png\"\n");
  Write(shadow / "a.png", "PNG");
  auto registry = Discover(install, user, FakePng);
  Check(registry.Find("one") && registry.Find("one")->folder == shadow &&
        registry.shadowed.size() == 2, "user shadow failed");
  fs::remove_all(root, ec);
  std::cout << "button_scheme tests passed\n";
}
