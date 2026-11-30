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
MAX_SURFACE_STATES = 256
SURFACE_REGISTERS = {0x2000: "surface_info", 0x2001: "color_info", 0x2002: "depth_info",
                     0x2208: "mode_control"}


class SurfaceInventory:
    """Track the register-declared color 0 and depth bindings of raster draws."""

    def __init__(self, view):
        self.values = {index: struct.unpack_from("<I", view, HEADER.size + index * 4)[0]
                       for index in SURFACE_REGISTERS}
        self.sources = dict.fromkeys(SURFACE_REGISTERS, "snapshot")
        self.initial = self.describe()
        self.states = []
        self.last_state = None
        self.omitted = 0

    def write(self, index, value):
        self.values[index] = value
        self.sources[index] = "packet" if value is not None else "unknown"

    def write_range(self, view, offset, start, count):
        for index in self.values:
            if start <= index < start + count:
                value = None if offset is None else PAYLOAD_WORD.unpack_from(view, offset + (index - start) * 4)[0]
                self.write(index, value)

    def packet_write(self, view, offset, word, count):
        packet_type = word >> 30
        if packet_type == 0 and count:
            start = word & 0x7fff
            if word & 0x8000:
                self.write_range(view, offset + (count - 1) * 4, start, 1)
            else:
                self.write_range(view, offset, start, count)
        elif packet_type == 3:
            opcode = (word >> 8) & 0x7f
            if opcode in (0x2d, 0x55, 0x56):  # Inline SET_CONSTANT, SET_CONSTANT2, SET_SHADER_CONSTANTS.
                header, = PAYLOAD_WORD.unpack_from(view, offset)
                if opcode != 0x2d:
                    self.write_range(view, offset + 4, header & 0xffff, count - 1)
                elif (header >> 16) & 0xff == 4:
                    self.write_range(view, offset + 4, 0x2000 + (header & 0x7ff), count - 1)
            elif opcode == 0x2f:  # LOAD_ALU_CONSTANT takes its values from external guest memory.
                if count < 3:
                    raise ValueError("invalid PM4 memory-backed register write")
                header, = PAYLOAD_WORD.unpack_from(view, offset + 4)
                if (header >> 16) & 0xff == 4:
                    length, = PAYLOAD_WORD.unpack_from(view, offset + 8)
                    self.write_range(view, None, 0x2000 + (header & 0x7ff), length & 0xfff)
            elif opcode == 0x45:  # COND_WRITE can depend on state outside the capture.
                if count < 6:
                    raise ValueError("invalid PM4 conditional register write")
                control, = PAYLOAD_WORD.unpack_from(view, offset)
                index, = PAYLOAD_WORD.unpack_from(view, offset + 16)
                if index in self.values and not control & 0x100 and control & 7:
                    value, = PAYLOAD_WORD.unpack_from(view, offset + 20)
                    self.write(index, value if control & 7 == 7 else None)
        # Type 1 and REG_RMW can only address registers below this range.

    def describe(self):
        surface, color, depth, mode = self.values.values()
        samples = None if surface is None else (surface >> 16) & 3
        mode = None if mode is None else mode & 7
        return dict(
            mode=mode, pitch_pixels=None if surface is None else surface & 0x3fff,
            guest_samples=1 << samples if samples is not None and samples < 3 else None,
            color_base_tiles=None if color is None or mode == 5 else color & 0x7ff,
            color_format=None if color is None or mode == 5 else (color >> 16) & 0xf,
            depth_base_tiles=None if depth is None else depth & 0x7ff,
            depth_format=None if depth is None else (depth >> 16) & 1,
            registers={name: dict(value=self.values[index], source=self.sources[index])
                       for index, name in SURFACE_REGISTERS.items()})

    def add_draw(self, location):
        mode = self.values[0x2208]
        if mode is not None and mode & 7 not in (4, 5):
            return
        state = (location["swap"], *self.values.values())
        if state == self.last_state:
            return
        self.last_state = state
        if len(self.states) < MAX_SURFACE_STATES:
            self.states.append(dict(**location, **self.describe()))
        else:
            self.omitted += 1

    def report(self):
        return dict(initial_register_state=self.initial, states=self.states, omitted_states=self.omitted,
                    scope=("First and subsequent changed register states at bin-allowed draws within each "
                           "swap in color/depth, depth-only or unknown mode. Color 0 and depth are declared "
                           "bindings. Effective attachment use, physical samples and ownership transfers "
                           "require runtime evidence."))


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
    surface_inventory = SurfaceInventory(view)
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
            if bin_allowed:
                surface_inventory.packet_write(view, offset, word, count)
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
                    if shape not in draw_shapes or bin_allowed:
                        location = dict(
                            swap=first_swap + swaps, stream=STREAMS[stream], address=address,
                            offset=packet_offset)
                        first_draw_packets.setdefault(shape, location)
                        if bin_allowed:
                            surface_inventory.add_draw(location)
                        if seed:
                            replay_seeds.append(dict(**location, opcode=opcode, initiator=initiator,
                                                     surface_state=surface_inventory.describe()))
                    draw_shapes[shape] += 1
                    allowed_draw_shapes[shape] += bin_allowed
            if opcode == 0x64 and not predicated:
                swaps += 1
        elif packet_type == 0:
            surface_inventory.packet_write(view, offset, word, count)
        offset += count * 4

    complete = frames == requested and not flags and swaps == frames
    return dict(schema=1, complete=complete, first_swap=first_swap, captured_frames=frames,
                requested_frames=requested, decoded_swaps=swaps, truncated=bool(flags),
                register_count=registers, bin_select=initial_bin["select"],
                bin_mask=initial_bin["mask"], packet_bytes=packet_bytes, dwords=dwords,
                packet_counts_by_stream=dict(stream_counts), type3_counts_by_opcode=dict(opcode_counts),
                draw_inventory=summarize_draws(draw_shapes, allowed_draw_shapes, first_draw_packets,
                                               missing_initiators, replay_seeds),
                surface_inventory=surface_inventory.report(),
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
