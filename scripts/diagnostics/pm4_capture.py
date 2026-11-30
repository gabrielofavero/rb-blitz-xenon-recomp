"""Inspect the bounded Xenos decoder input emitted by an instrumented run."""

import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
import struct
import sys


HEADER = struct.Struct("<8s11I")
PACKET = struct.Struct("<5I")
REGISTER_COUNT = 0x5003
PACKET_LIMIT = 8 * 1024 * 1024
STREAMS = ("primary", "indirect", "direct")


def analyze(path):
    path = Path(path)
    register_end = HEADER.size + REGISTER_COUNT * 4
    if not register_end <= path.stat().st_size <= register_end + PACKET_LIMIT:
        raise ValueError("capture size is outside the bounded PM4 format")
    data = path.read_bytes()
    (magic, swap_lo, swap_hi, frames, requested, flags, registers, packet_bytes,
     select_lo, select_hi, mask_lo, mask_hi) = HEADER.unpack_from(data)
    first_swap = swap_lo | (swap_hi << 32)
    if (magic != b"RXPM4V1\0" or registers != REGISTER_COUNT or not first_swap or
            not 0 <= frames <= requested <= 8 or not requested or flags & ~1 or
            len(data) != register_end + packet_bytes):
        raise ValueError("invalid PM4 capture header")

    view = memoryview(data)
    offset = register_end
    stream_counts, opcode_counts = Counter(), Counter()
    swaps = 0
    dwords = 0
    while offset < len(view):
        if len(view) - offset < PACKET.size:
            raise ValueError("partial PM4 record header")
        stream, address, packet_offset, word, count = PACKET.unpack_from(view, offset)
        offset += PACKET.size
        packet_type = word >> 30
        expected = 0
        if word and packet_type != 2:
            expected = 2 if packet_type == 1 else ((word >> 16) & 0x3fff) + 1
        if (stream >= len(STREAMS) or (address | packet_offset) & 3 or
                count != expected or count * 4 > len(view) - offset):
            raise ValueError("invalid PM4 record address, stream or packet length")
        stream_counts[STREAMS[stream]] += 1
        dwords += 1 + count
        if packet_type == 3:
            opcode = (word >> 8) & 0x7f
            opcode_counts[f"0x{opcode:02x}"] += 1
            if opcode == 0x64 and not word & 1:
                swaps += 1
        offset += count * 4

    complete = frames == requested and not flags and swaps == frames
    return dict(schema=1, complete=complete, first_swap=first_swap, captured_frames=frames,
                requested_frames=requested, decoded_swaps=swaps, truncated=bool(flags),
                register_count=registers, bin_select=select_lo | (select_hi << 32),
                bin_mask=mask_lo | (mask_hi << 32), packet_bytes=packet_bytes, dwords=dwords,
                packet_counts_by_stream=dict(stream_counts), type3_counts_by_opcode=dict(opcode_counts),
                register_sha256=hashlib.sha256(view[HEADER.size:register_end]).hexdigest(),
                packet_sha256=hashlib.sha256(view[register_end:]).hexdigest(),
                replay_scope="Decoder input and initial registers. External guest memory and GPU resources are absent.")


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture", type=Path)
    parser.add_argument("--output", type=Path)
    parser.add_argument("--require-complete", action="store_true")
    args = parser.parse_args(argv)
    try:
        result = analyze(args.capture)
        encoded = json.dumps(result, indent=2) + "\n"
        if args.output:
            with args.output.open("x", encoding="utf-8") as output:
                output.write(encoded)
        else:
            print(encoded, end="")
        return 2 if args.require_complete and not result["complete"] else 0
    except (OSError, ValueError, struct.error) as error:
        print(f"PM4 capture error: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
