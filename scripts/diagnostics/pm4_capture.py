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
PAYLOAD_WORD = struct.Struct(">I")  # Packet payloads preserve guest byte order.
REGISTER_COUNT = 0x5003
PACKET_LIMIT = 8 * 1024 * 1024
STREAMS = ("primary", "indirect", "direct")
DRAW_INITIATOR_DWORD = {0x22: 1, 0x36: 0}  # DRAW_INDX, DRAW_INDX_2
BIN_WRITES = {0x50: ("mask", 0, 2), 0x51: ("select", 0, 2),
              0x60: ("mask", 0, 1), 0x61: ("mask", 32, 1),
              0x62: ("select", 0, 1), 0x63: ("select", 32, 1)}
DMA_INDEX = 0
AUTO_INDEX = 2
TRIANGLE_LIST = 4
RECTANGLE_LIST = 8
MAX_DRAW_SHAPES = 32
MAX_REPLAY_SEEDS = 64


def summarize_draws(shapes, allowed, first_packets, missing_initiators, replay_seeds):
    rows = []
    for shape, packets in shapes.most_common(MAX_DRAW_SHAPES):
        primitive, source, major_mode, count, index_bits, predicated = shape
        rows.append(dict(primitive=primitive, source=source, major_mode=major_mode,
                         index_count=count, index_bits=index_bits, predicated=predicated,
                         packets=packets, bin_allowed_packets=allowed[shape],
                         first_packet=first_packets[shape]))
    candidate_count = sum(packets for shape, packets in allowed.items() if is_replay_seed_shape(shape))
    return dict(
        packets=sum(shapes.values()), bin_allowed_packets=sum(allowed.values()),
        missing_initiators=missing_initiators, distinct_shapes=len(shapes),
        omitted_shapes=max(0, len(shapes) - MAX_DRAW_SHAPES),
        three_vertex_auto_index_packets=candidate_count,
        three_vertex_auto_index_locations=replay_seeds,
        omitted_three_vertex_locations=candidate_count - len(replay_seeds),
        shapes=rows,
        scope=("Draw initiators in visited packets and eligibility under Xenos bin predication. "
               "Execution, render state, shader identity and resources require additional evidence.")
    )


def is_replay_seed_shape(shape):
    primitive, source, _, count, _, _ = shape
    return primitive in (TRIANGLE_LIST, RECTANGLE_LIST) and source == AUTO_INDEX and count == 3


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
    draw_shapes, allowed_draw_shapes, first_draw_packets = Counter(), Counter(), {}
    replay_seeds = []
    initial_bin = {"select": select_lo | (select_hi << 32), "mask": mask_lo | (mask_hi << 32)}
    bin_state = initial_bin.copy()
    missing_initiators = 0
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
            predicated = bool(word & 1)
            bin_allowed = not predicated or bool(bin_state["select"] & bin_state["mask"])
            if opcode in BIN_WRITES and bin_allowed:
                field, shift, words = BIN_WRITES[opcode]
                if count != words:
                    raise ValueError("invalid PM4 bin state write")
                value = int.from_bytes(view[offset:offset + words * PAYLOAD_WORD.size], "big")
                mask = ((1 << (32 * words)) - 1) << shift
                bin_state[field] = (bin_state[field] & ~mask) | (value << shift)
            initiator_index = DRAW_INITIATOR_DWORD.get(opcode)
            if initiator_index is not None:
                if initiator_index >= count:
                    missing_initiators += 1
                else:
                    initiator, = PAYLOAD_WORD.unpack_from(view, offset + initiator_index * PAYLOAD_WORD.size)
                    source = (initiator >> 6) & 3
                    shape = (initiator & 63, source, (initiator >> 8) & 3, initiator >> 16,
                             32 if source == DMA_INDEX and initiator & (1 << 11)
                             else 16 if source == DMA_INDEX else None, predicated)
                    seed = bin_allowed and len(replay_seeds) < MAX_REPLAY_SEEDS and is_replay_seed_shape(shape)
                    if shape not in draw_shapes or seed:
                        location = dict(
                            swap=first_swap + swaps, stream=STREAMS[stream], address=address,
                            offset=packet_offset)
                        first_draw_packets.setdefault(shape, location)
                        if seed:
                            replay_seeds.append(dict(**location, opcode=opcode, initiator=initiator))
                    draw_shapes[shape] += 1
                    allowed_draw_shapes[shape] += bin_allowed
            if opcode == 0x64 and not predicated:
                swaps += 1
        offset += count * 4

    complete = frames == requested and not flags and swaps == frames
    return dict(schema=1, complete=complete, first_swap=first_swap, captured_frames=frames,
                requested_frames=requested, decoded_swaps=swaps, truncated=bool(flags),
                register_count=registers, bin_select=initial_bin["select"],
                bin_mask=initial_bin["mask"], packet_bytes=packet_bytes, dwords=dwords,
                packet_counts_by_stream=dict(stream_counts), type3_counts_by_opcode=dict(opcode_counts),
                draw_inventory=summarize_draws(draw_shapes, allowed_draw_shapes, first_draw_packets,
                                               missing_initiators, replay_seeds),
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
