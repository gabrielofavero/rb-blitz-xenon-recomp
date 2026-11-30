// SPDX-License-Identifier: GPL-2.0-only
#include "check.h"
#include "gpu/xenos/pm4_capture.h"

#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;
using rb_blitz::test::BeginCase;
using rex::gpu::Pm4Capture;
using rex::gpu::Pm4Stream;
using rex::memory::RingBuffer;
using rex::u8;
using rex::u32;
using rex::u64;
using rex::xenos::RegisterFile;

constexpr u64 kFirstBoundary = 0x1'0000'0005;
constexpr u64 kBinSelect = 0x1020'3040'5060'7080;
constexpr u64 kBinMask = 0xFEDC'BA98'7654'3210;
constexpr size_t kMiddleRegister = RegisterFile::kRegisterCount / 2;
constexpr size_t kRecordHeaderBytes = 5 * sizeof(u32);

void AppendWord(std::vector<u8>& bytes, u32 word) {
  for (unsigned shift = 0; shift < 32; shift += 8) {
    bytes.push_back(static_cast<u8>(word >> shift));
  }
}

std::vector<u8> ExpectedHeader(u32 completed, u32 requested, bool truncated, u32 packet_bytes) {
  std::vector<u8> expected{'R', 'X', 'P', 'M', '4', 'V', '1', 0};
  for (u32 value : {0x0000'0006u, 1u, completed, requested,
                    truncated ? 1u : 0u, static_cast<u32>(RegisterFile::kRegisterCount), packet_bytes,
                    0x5060'7080u, 0x1020'3040u, 0x7654'3210u, 0xFEDC'BA98u}) {
    AppendWord(expected, value);
  }
  for (size_t index = 0; index < RegisterFile::kRegisterCount; ++index) {
    const u32 value = index == 0 ? 0x0123'4567u
                      : index == kMiddleRegister ? 0x89AB'CDEFu
                      : index == RegisterFile::kRegisterCount - 1 ? 0xDEAD'BEEFu
                                                                  : 0;
    AppendWord(expected, value);
  }
  return expected;
}

RegisterFile MakeRegisters() {
  RegisterFile registers;
  registers.values[0] = 0x0123'4567;
  registers.values[kMiddleRegister] = 0x89AB'CDEF;
  registers.values[RegisterFile::kRegisterCount - 1] = 0xDEAD'BEEF;
  return registers;
}

std::vector<u8> ReadCapture(const fs::path& path) {
  std::ifstream input(path, std::ios::binary);
  CHECK_TRUE(input.is_open());
  return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

std::vector<u8> RecordTwoFrames(const fs::path& path) {
  Pm4Capture capture(path, "any", 1, 2);
  RegisterFile registers = MakeRegisters();
  capture.OnSwap(kFirstBoundary - 1, registers, 0, 0);
  CHECK_FALSE(capture.started());
  CHECK_FALSE(capture.Write());
  capture.OnSwap(kFirstBoundary, registers, kBinSelect, kBinMask);
  CHECK_TRUE(capture.recording());

  // A primary packet payload wraps past the end of the guest ring.
  std::array<u8, 16> primary_bytes{0x89, 0xAB, 0xCD, 0xEF, 0x10, 0x32, 0x54, 0x76,
                                   0, 0, 0, 0, 0x01, 0x23, 0x45, 0x67};
  RingBuffer primary(primary_bytes.data(), primary_bytes.size());
  primary.SetReadOffset(12);
  primary.SetWriteOffset(8);
  capture.Record(primary, 0xC002'3F00, 3, Pm4Stream::kPrimary, 0x1000, 8);
  CHECK_EQ(primary.GetReadOffset(), 12);
  CHECK_EQ(primary.GetReadCount(), 12);

  // The nested stream payload follows its parent packet in execution order.
  std::array<u8, 8> indirect_bytes{0xDE, 0xAD, 0xBE, 0xEF, 0, 0, 0, 0};
  RingBuffer indirect(indirect_bytes.data(), indirect_bytes.size());
  indirect.SetWriteOffset(4);
  capture.Record(indirect, 0x0000'0700, 1, Pm4Stream::kIndirect, 0x2000, 0);
  CHECK_EQ(indirect.GetReadOffset(), 0);

  registers.values[0] = 0;
  capture.OnSwap(kFirstBoundary + 1, registers, 0, 0);
  CHECK_EQ(capture.frame_count(), 1);
  CHECK_TRUE(capture.recording());
  capture.Record(indirect, 0x8000'0000, 0, Pm4Stream::kDirect, 0x3000, 16);
  capture.OnSwap(kFirstBoundary + 2, registers, 0, 0);
  CHECK_FALSE(capture.recording());
  capture.Record(indirect, 0xDEAD'BEEF, 1, Pm4Stream::kIndirect, 0x2000, 4);
  capture.OnSwap(kFirstBoundary + 3, registers, 0, 0);
  CHECK_EQ(capture.frame_count(), 2);
  CHECK_EQ(capture.packet_bytes(), 3 * kRecordHeaderBytes + 16);
  CHECK_FALSE(capture.truncated());
  CHECK_TRUE(capture.Write());
  return ReadCapture(path);
}

void TestTruncatedPayload(const fs::path& path) {
  BeginCase("short PM4 payload sets the truncation flag and preserves previous records");
  Pm4Capture capture(path, "any", 0, 1);
  capture.OnSwap(kFirstBoundary, MakeRegisters(), kBinSelect, kBinMask);
  std::array<u8, 8> bytes{};
  RingBuffer reader(bytes.data(), bytes.size());
  reader.SetWriteOffset(4);
  capture.Record(reader, 0x8000'0000, 0, Pm4Stream::kPrimary, 0x1000, 0);
  capture.Record(reader, 0xC001'3F00, 2, Pm4Stream::kPrimary, 0x1000, 4);
  CHECK_TRUE(capture.truncated());
  CHECK_FALSE(capture.recording());
  CHECK_EQ(reader.GetReadOffset(), 0);
  CHECK_TRUE(capture.Write());
  auto expected = ExpectedHeader(0, 1, true, kRecordHeaderBytes);
  for (u32 value : {0u, 0x1000u, 0u, 0x8000'0000u, 0u}) AppendWord(expected, value);
  CHECK_TRUE(ReadCapture(path) == expected);
}

void TestCaptureBudget(const fs::path& path) {
  BeginCase("PM4 capture accepts an exact budget and rejects the next record atomically");
  Pm4Capture capture(path, "any", 0, 1);
  capture.OnSwap(kFirstBoundary, MakeRegisters(), kBinSelect, kBinMask);
  constexpr size_t kPayloadBytes = Pm4Capture::kPacketBytes - kRecordHeaderBytes;
  std::vector<u8> bytes(Pm4Capture::kPacketBytes, 0x3C);
  RingBuffer reader(bytes.data(), bytes.size());
  reader.SetWriteOffset(kPayloadBytes);
  capture.Record(reader, 0xC000'1000, kPayloadBytes / sizeof(u32),
                 Pm4Stream::kDirect, 0x4000, 0);
  CHECK_EQ(capture.packet_bytes(), Pm4Capture::kPacketBytes);
  CHECK_FALSE(capture.truncated());
  capture.Record(reader, 0x8000'0000, 0, Pm4Stream::kDirect, 0x4000, 4);
  CHECK_TRUE(capture.truncated());
  CHECK_EQ(capture.packet_bytes(), Pm4Capture::kPacketBytes);
  CHECK_TRUE(capture.Write());
  auto expected = ExpectedHeader(0, 1, true, Pm4Capture::kPacketBytes);
  for (u32 value : {2u, 0x4000u, 0u, 0xC000'1000u, static_cast<u32>(kPayloadBytes / sizeof(u32))}) {
    AppendWord(expected, value);
  }
  expected.insert(expected.end(), kPayloadBytes, 0x3C);
  CHECK_TRUE(ReadCapture(path) == expected);
}

}  // namespace

int main() {
  BeginCase("PM4 capture serializes deterministic register state and ordered packets");
  const auto suffix = std::chrono::steady_clock::now().time_since_epoch().count();
  const fs::path directory = "rb_blitz-pm4-capture-" + std::to_string(suffix);
  std::error_code error;
  const bool created = fs::create_directory(directory, error);
  CHECK_TRUE(created && !error);
  if (!created || error) return rb_blitz::test::Finish();

  const auto first = directory / "first.rxpm4";
  const auto repeat = directory / "repeat.rxpm4";
  const auto short_payload = directory / "short-payload.rxpm4";
  const auto budget = directory / "budget.rxpm4";
  const auto capture = RecordTwoFrames(first);
  auto expected = ExpectedHeader(2, 2, false, 3 * kRecordHeaderBytes + 16);
  for (u32 value : {0u, 0x1000u, 8u, 0xC002'3F00u, 3u}) AppendWord(expected, value);
  expected.insert(expected.end(), {0x01, 0x23, 0x45, 0x67, 0x89, 0xAB,
                                   0xCD, 0xEF, 0x10, 0x32, 0x54, 0x76});
  for (u32 value : {1u, 0x2000u, 0u, 0x0000'0700u, 1u}) AppendWord(expected, value);
  expected.insert(expected.end(), {0xDE, 0xAD, 0xBE, 0xEF});
  for (u32 value : {2u, 0x3000u, 16u, 0x8000'0000u, 0u}) AppendWord(expected, value);
  CHECK_TRUE(capture == expected);
  CHECK_TRUE(RecordTwoFrames(repeat) == capture);
  TestTruncatedPayload(short_payload);
  TestCaptureBudget(budget);

  for (const auto& path : {first, repeat, short_payload, budget}) {
    fs::remove(path, error);
  }
  fs::remove(directory, error);
  return rb_blitz::test::Finish();
}
