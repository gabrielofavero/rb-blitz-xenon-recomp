// SPDX-License-Identifier: GPL-2.0-only
#include "check.h"
#include "fs/native_song_edat.h"
#include "fs/native_song_ps3_mogg.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace {

namespace fs = std::filesystem;
using namespace rb_blitz::test;
using rb_blitz::fs::NativePs3MidiRapPath;
using rb_blitz::fs::PrepareNativePs3Mogg;
using rb_blitz::fs::ReadNativePs3Midi;
using Bytes = std::vector<uint8_t>;

// Independent AES-CMAC, CBC and CTR test vectors over synthetic MIDI and Ogg.
// The protected fixture uses the literal branch of the EDAT range coder.
constexpr std::string_view kMidi =
    "4d546864000000060001000101e04d54726b0000000400ff2f00";

constexpr std::string_view kFreeEdat =
    "4e5044000000000200000003000000005550383830322d424c555333303436335f30302d424c49545a5f5445"
    "5354000000000000000000000000000000000000202122232425262728292a2b2c2d2e2f3c1c3bdf87dda362"
    "4b60dde2f223a283e4ca53c056673209904a5bf4912289cf000000000000000000000000000000000000000c"
    "00004000000000000000001a257fbe1eee2decd4f093c6e5ecff71f075a0ac4d2894c34e4934033d6429fb33"
    "0000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
    "000000000000000000000000000000000000000000000000000000000000000000000000ee827032d55dcb70"
    "af63f5906b174a53c8e51c16adec00893dc9498e46a02fbc54f98094f134feeb9ee79ae19cf62a3e";

constexpr std::string_view kLicensedEdat =
    "4e5044000000000200000002000000005550383830322d424c555333303436335f30302d424c49545a5f5445"
    "5354000000000000000000000000000000000000202122232425262728292a2b2c2d2e2f31fdd0f21efb1102"
    "6fcb1d10900d03df00000000000000000000000000000000000000000000000000000000000000000000000d"
    "00004000000000000000001a1fd992b80494995dd92255b7859eb245f9f67dfcfc590505228499e5d7c0005d"
    "0000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
    "0000000000000000000000000000000000000000000000000000000000000000000000000275905e16a622a8"
    "19b2e44429b219d43000fd900f14c7cc2bc7899114d3b2f74d266b5ebf6e0553e6c7ed443cd113a212bae5f6"
    "471adc196d53a7b95ac178d2";

constexpr std::string_view kRap =
    "000102030405060708090a0b0c0d0e0f";

constexpr std::string_view kOgg =
    "4f676753000200000000000000007b0000000000000090ac4011011e01766f72626973000000000a44ac0000"
    "000000000000000000000000b8014f676753000000000000000000007b00000001000000613bcd9702101303"
    "766f7262697300000000000000000105766f726269730100000000800000000000014f676753000080000000"
    "000000007b000000020000003c3f72c602010100004f676753000458010000000000007b00000003000000f8"
    "d034a40201010000";

constexpr std::string_view kMogg11 =
    "0b0000002c00000010000000204e0000010000000000000000000000ff000000000000000000000000000000"
    "3a64f37735726d0e7ee8fb0d285806f085e6c527c69ea2cbc63845cc7ac4861a825eab35c83a593fef4d5af1"
    "b297a2bb54b1642606b3a735b725ad2a0eeaf4764c8afb20ad717a26d625e5d9c06feae59d12d63a64882b2b"
    "7c4202e116faddf965e2a731f6e1e631b81d9508737296077aa3b9055c7f9692833a419cb7e9ac9d1256d779"
    "e479d853b0d90d3836ce9a36649dc1e85fecf6c450b9f46a3777c4f22268b53b645f570c5b0b5e609c4446a0"
    "b8d03e68f724da77";

// These headers select the same CTR stream as the v11 fixture through each key profile.
constexpr std::string_view kLegacyMoggMask = "d89ceff0a244d8ca558a12c572270493";
constexpr std::string_view kMogg14Mask = "ba12e0a67f1d11589a4d4ae3f904e0a1";
constexpr std::string_view kMogg16Mask = "c85ace76d73703f68df42d722b6cfa94";

Bytes Hex(std::string_view hex) {
  const auto nibble = [](char c) { return c <= '9' ? c - '0' : c - 'a' + 10; };
  Bytes bytes;
  for (size_t i = 0; i < hex.size(); i += 2) {
    bytes.push_back(static_cast<uint8_t>(nibble(hex[i]) * 16 + nibble(hex[i + 1])));
  }
  return bytes;
}

void Write(const fs::path& path, const Bytes& bytes) {
  std::ofstream output(path, std::ios::binary);
  output.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
  output.close();
  CHECK_TRUE(output);
}

Bytes Read(const fs::path& path) {
  std::ifstream input(path, std::ios::binary);
  return Bytes(std::istreambuf_iterator<char>{input}, {});
}

}  // namespace

int main() {
  const auto root = fs::temp_directory_path() /
      ("rb-blitz-ps3-assets-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  if (!fs::create_directory(root)) return 1;
  std::string error;

  BeginCase("plaintext MIDI and authenticated freely licensed EDAT");
  const auto expected_midi = Hex(kMidi);
  const auto midi = root / "plaintext.mid.edat";
  Write(midi, expected_midi);
  CHECK_TRUE(ReadNativePs3Midi(midi, {}, {}, error) == expected_midi);
  CHECK_TRUE(NativePs3MidiRapPath(midi, root).empty());

  const auto free = root / "fixture.mid.edat";
  auto free_edat = Hex(kFreeEdat);
  Write(free, free_edat);
  CHECK_TRUE(ReadNativePs3Midi(free, "BLITZ_TEST", {}, error) == expected_midi);
  CHECK_FALSE(ReadNativePs3Midi(free, "blitz_test", {}, error));
  CHECK_TRUE(error.find("USRDIR group") != std::string::npos);
  const auto renamed = root / "renamed.mid.edat";
  Write(renamed, free_edat);
  CHECK_FALSE(ReadNativePs3Midi(renamed, "BLITZ_TEST", {}, error));
  free_edat.back() ^= 1;
  Write(free, free_edat);
  CHECK_FALSE(ReadNativePs3Midi(free, "BLITZ_TEST", {}, error));
  CHECK_TRUE(error.find("block authentication") != std::string::npos);

  BeginCase("protected compressed EDAT requires the matching local RAP");
  const auto protected_midi = root / "licensed.mid.edat";
  const auto rap = root / "UP8802-BLUS30463_00-BLITZ_TEST.rap";
  auto protected_edat = Hex(kLicensedEdat);
  Write(protected_midi, protected_edat);
  CHECK_TRUE(NativePs3MidiRapPath(protected_midi, root) == rap);
  CHECK_TRUE(NativePs3MidiRapPath(protected_edat, root) == rap);
  CHECK_FALSE(ReadNativePs3Midi(protected_midi, {}, root, error));
  CHECK_TRUE(error.find("local RAP") != std::string::npos);
  Write(rap, Bytes(16, 0xff));
  CHECK_FALSE(ReadNativePs3Midi(protected_midi, {}, root, error));
  CHECK_TRUE(error.find("header authentication") != std::string::npos);
  const auto synthetic_rap = Hex(kRap);
  const auto renamed_rap = root / "song license.RAP";
  Write(renamed_rap, synthetic_rap);
  const std::array fallback_raps{renamed_rap};
  CHECK_TRUE(ReadNativePs3Midi(protected_midi, {}, root, error, fallback_raps) == expected_midi);
  CHECK_TRUE(Read(renamed_rap) == synthetic_rap);
  Write(rap, synthetic_rap);
  CHECK_TRUE(ReadNativePs3Midi(protected_midi, {}, root, error) == expected_midi);
  CHECK_TRUE(Read(rap) == synthetic_rap);
  CHECK_TRUE(Read(protected_midi) == protected_edat);
  protected_edat[17] = '/';
  CHECK_TRUE(NativePs3MidiRapPath(protected_edat, root).empty());

  BeginCase("encrypted v11 MOGG preserves multichannel Vorbis through counter rollover");
  const auto encrypted_audio = root / "input.mogg";
  const auto wrapped_audio = root / "output.mogg";
  auto encrypted_bytes = Hex(kMogg11);
  Write(encrypted_audio, encrypted_bytes);
  if (const auto audio = PrepareNativePs3Mogg(encrypted_audio, wrapped_audio, error)) {
    CHECK_EQ(audio->channels, 10);
    CHECK_EQ(audio->sample_rate, 44100);
    CHECK_EQ(audio->samples, 344);
    const auto expected_ogg = Hex(kOgg);
    const auto output = Read(wrapped_audio);
    CHECK_TRUE(output.size() > expected_ogg.size());
    CHECK_TRUE(output.size() > expected_ogg.size() && output.front() == 10 &&
               std::equal(expected_ogg.rbegin(), expected_ogg.rend(), output.rbegin()));
  } else {
    Fail(__FILE__, __LINE__, error);
  }
  CHECK_TRUE(Read(encrypted_audio) == encrypted_bytes);
  CHECK_FALSE(fs::exists(root / "output.mogg.decoded"));
  const auto corrupted_audio = root / "corrupt.mogg";
  encrypted_bytes.back() ^= 1;
  Write(encrypted_audio, encrypted_bytes);
  CHECK_FALSE(PrepareNativePs3Mogg(encrypted_audio, corrupted_audio, error));
  CHECK_FALSE(fs::exists(corrupted_audio));
  CHECK_FALSE(fs::exists(root / "corrupt.mogg.decoded"));

  BeginCase("PS3 v12, v13, v14, and v16 keep decoded Vorbis packets");
  struct MoggProfile {
    uint8_t version;
    std::string_view mask;
  };
  constexpr MoggProfile profiles[] = {
      {12, kLegacyMoggMask}, {13, kLegacyMoggMask}, {14, kMogg14Mask}, {16, kMogg16Mask},
  };
  const auto original = Hex(kMogg11);
  const auto expected_ogg = Hex(kOgg);
  const auto seeds = Hex("7856341200000000214365870000000000000000000000000000000000000000");
  const auto seed_index = Hex("0900000000000000");
  for (const auto& profile : profiles) {
    constexpr size_t kPayloadOffset = 44;
    Bytes fixture(original.begin(), original.begin() + kPayloadOffset);
    fixture[0] = profile.version;
    fixture[4] = 100;
    fixture.insert(fixture.end(), seeds.begin(), seeds.end());
    const auto mask = Hex(profile.mask);
    fixture.insert(fixture.end(), mask.begin(), mask.end());
    fixture.insert(fixture.end(), seed_index.begin(), seed_index.end());
    fixture.insert(fixture.end(), original.begin() + kPayloadOffset, original.end());
    Write(encrypted_audio, fixture);
    const auto destination = root / ("prepared-" + std::to_string(profile.version) + ".mogg");
    if (const auto audio = PrepareNativePs3Mogg(encrypted_audio, destination, error)) {
      CHECK_EQ(audio->channels, 10);
      CHECK_EQ(audio->sample_rate, 44100);
      CHECK_EQ(audio->samples, 344);
      const auto output = Read(destination);
      CHECK_TRUE(output.size() > expected_ogg.size() && output.front() == 10 &&
                 std::equal(expected_ogg.rbegin(), expected_ogg.rend(), output.rbegin()));
    } else {
      Fail(__FILE__, __LINE__, error);
    }
    CHECK_TRUE(Read(encrypted_audio) == fixture);
  }

  fs::remove_all(root);
  return Finish();
}
