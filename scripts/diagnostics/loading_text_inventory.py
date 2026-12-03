"""Export loading text evidence from a local Xbox 360 dump to an ignored directory."""

import argparse
import hashlib
import json
import re
import struct
import subprocess
import sys
import tomllib
from bisect import bisect_left
from collections import defaultdict
from html import escape
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts/assets"))
from hmx_ark import load_header
from hmx_milo import Milo
from translation_catalog import LOADING_OVERRIDES, LOADING_OVERRIDE_ROW

LOCALES = ("deu", "eng", "esl", "fre", "ita", "ptb")
SCENES = (
    "ui/loading/gen/loading.milo_xbox", "ui/net/gen/server_connect.milo_xbox",
    "ui/content_refresh/gen/content_refresh.milo_xbox",
    "ui/startup/gen/autosave_warning.milo_xbox",
    "ui/loading_spinners/gen/spinner_autosave.milo_xbox",
    "ui/loading_spinners/gen/spinner_hoz.milo_xbox",
    "ui/loading_spinners/gen/spinner_vert.milo_xbox",
    "ui/content_loading/gen/content_art.milo_xbox",
)
RECORDS = (
    "ui/loading/gen/loading.dtb", "ui/net/gen/server_connect.dtb",
    "ui/content_refresh/gen/content_refresh.dtb", "ui/startup/gen/autosave_icon_startup.dtb",
    "ui/startup/gen/startup.dtb", "ui/loading_spinners/gen/loading_spinners.dtb",
    "ui/splash/gen/splash.dtb", "config/gen/powerups.dtb",
    "ui/gen/ui.dtb", "ui/gen/global.dtb",
    "ui/song_select/gen/song_select.dtb", "ui/powerup_select/gen/powerup_select.dtb",
    "ui/pause/gen/pause_to_new_game.dtb", "ui/difficulty_select/gen/difficulty_select.dtb",
)
TIP_ROW = re.compile(r"\(<0:(\d+)> (loading_tip_\d\d) <1:(\d+)>\)")
POWERUP_ROW = re.compile(
    r"\((\w+) ((?:\((?:cred_unlock|type) [^)]+\) ?){2})"
)
LOCALE_ROW = re.compile(
    r'^\((\w+) "((?:[^"\\]|\\.)*)"\)\r?$', re.MULTILINE | re.DOTALL
)
DIRECTIVE = re.compile(r"^(#ifn?def \w+|<8:\d+>|<9:\d+>)\r?$", re.MULTILINE)
STATUS_TOKEN = re.compile(r"(?:loading_|server_connect_|song_info_cache_|global_options_)\w+")
OTHER_TOKENS = {
    "autosave_copy", "autoplay", "autoplay_desc", "inline_help_fmt",
    "inline_help_back", "inline_help_continue", "inline_help_skip",
    "helpbar_back", "helpbar_continue", "helpbar_skip", "splash_press_start",
    "trophy_disk_space_error",
}
SCRIPT_ATOM = re.compile(r'"(?:[^"\\]|\\.)*"|\w+', re.ASCII)
LOADING_ROUTES = {"content_refresh_panel", "loading_screen", "refresh_content",
                  "server_connect_screen"}


class Archive:
    def __init__(self, path):
        self.header = load_header(path)
        self.parts = self.header.ark_parts(path)
        self.entries = {entry.path.removeprefix("./"): entry for entry in self.header.files}

    def read(self, path):
        entry = self.entries[path]
        part, offset = self.header.select_ark(entry.offset)
        with open(self.parts[part], "rb") as stream:
            stream.seek(offset)
            data = stream.read(entry.size)
        if entry.compressed or len(data) != entry.size:
            raise ValueError(f"Expected a complete uncompressed record: {path}")
        return data


def locale_rows(decoded, wanted):
    predicates = []
    rows = defaultdict(list)
    events = [(m.start(), m) for m in DIRECTIVE.finditer(decoded)]
    events += [(m.start(), m) for m in LOCALE_ROW.finditer(decoded)]
    for _, match in sorted(events):
        item = match[1]
        if item.startswith("#if"):
            directive, macro = item.split()
            predicates.append((macro, directive == "#ifdef"))
        elif item.startswith("<8:"):
            macro, defined = predicates.pop()
            predicates.append((macro, not defined))
        elif item.startswith("<9:"):
            predicates.pop()
        elif item in wanted or STATUS_TOKEN.fullmatch(item):
            text = re.sub(r"\\(.)", r"\1", match[2], flags=re.DOTALL)
            rows[item].append({"text": text, "requires_macros": dict(predicates)})
    return dict(sorted(rows.items()))


def xbox_texts(rows):
    macros = {"HX_XBOX"}
    texts = {}
    for token, branches in rows.items():
        for branch in branches:
            if all((macro in macros) == defined
                   for macro, defined in branch["requires_macros"].items()):
                if token in texts:
                    raise ValueError(f"Overlapping Xbox English locale entries for {token}")
                texts[token] = branch["text"]
    return texts


def english_report(locales):
    def cell(text):
        text = text.replace("\r\n", "\n").replace("\r", "\n")
        return escape(text, quote=False).translate(str.maketrans({
            "\\": "&#92;", "|": "&#124;", "`": "&#96;", "*": "&#42;", "\n": "<br>",
        })) or "*(empty)*"

    def table(entries):
        yield "| ID | Text in English |"
        yield "| --- | --- |"
        for token, text in entries:
            yield f"| `{token}` | {cell(text)} |"

    yield "# English loading texts"
    yield ""
    yield "Xbox 360 archive wording before the generated payload and live input changes."
    yield "Some entries are candidates with no confirmed screen route. Tip 15 is"
    yield "present in the locale and omitted from the song-tip chooser."
    yield ""
    texts_by_variant = {variant: xbox_texts(rows["eng"]) for variant, rows in locales.items()}
    if len(texts_by_variant) == 2 and texts_by_variant["retail"] == texts_by_variant["ultimate"]:
        texts_by_variant = {"retail and Ultimate": texts_by_variant["retail"]}
    for variant, texts in texts_by_variant.items():
        yield f"## Archive tokens ({variant})"
        yield ""
        yield from table(texts.items())
        yield ""

    hidden_path = ROOT / "src/loading/hidden_tips.inc"
    hidden = re.findall(r'^"(loading_tip_\d{2})",$',
                        hidden_path.read_text(encoding="utf-8"), re.MULTILINE)
    if hidden:
        yield "## Tips hidden from selection"
        yield ""
        yield "Both choosers skip these IDs. The archive wording is shown for reference."
        yield ""
        for variant, texts in texts_by_variant.items():
            yield f"### {variant}"
            yield ""
            yield from table((token, texts[token]) for token in hidden if token in texts)
            yield ""

    with (ROOT / "assets/translations/eng.toml").open("rb") as catalog:
        entries = tomllib.load(catalog)
    modes = {
        "default": "Default", "controller": "Controller", "keyboard": "Keyboard", "mouse": "Mouse",
        "touch": "Touch (base)", "touch_inverted": "Touch (inverted swipe)",
        "touch_tilt": "Touch (tilt)", "touch_shake": "Touch (shake)",
    }
    overrides = LOADING_OVERRIDE_ROW.findall(LOADING_OVERRIDES.read_text(encoding="utf-8"))
    yield "## Loading adaptations"
    yield ""
    yield "`{touch_overdrive}` displays the Overdrive icon when the image is available."
    if icon_name := entries.get("recomp.loading.overdrive_icon"):
        yield f"The text fallback is “{cell(icon_name)}”."
    yield ""
    for variant, texts in texts_by_variant.items():
        yield f"### {variant}"
        yield ""
        yield "| ID | Original English | Adapted English |"
        yield "| --- | --- | --- |"
        for token, base, touch_only in overrides:
            variants = ["Physical input: original wording"] if touch_only else []
            for mode, label in modes.items():
                key = f"{base}.{mode}"
                if key not in entries:
                    continue
                if mode == "touch":
                    if f"{base}.touch_inverted" in entries:
                        label = "Touch (normal swipe)"
                    elif f"{base}.touch_tilt" in entries:
                        label = "Touch (tap only)"
                variants.append(f"{label}: {cell(entries[key])}")
            yield f"| `{token}` | {cell(texts[token])} | {'<br>'.join(variants)} |"
        yield ""
    yield "## Project loading and graphics catalog keys"
    yield ""
    yield from table((key, text) for key, text in sorted(entries.items())
                     if key.startswith(("recomp.graphics.", "recomp.loading.")))


def powerup_rows(decoded):
    rows = []
    for token, fields in POWERUP_ROW.findall(decoded):
        values = dict(re.findall(r"\((\w+) ([^)]+)\)", fields))
        if values["type"] != "upgrade":
            cred = int(re.fullmatch(r"<0:(\d+)>", values["cred_unlock"])[1])
            rows.append({"token": token, "slot_type": values["type"],
                         "cred_unlock": cred, "description_token": token + "_desc"})
    return sorted(rows, key=lambda row: row["cred_unlock"])


def scene_objects(path, data, locale_tokens):
    stream = Milo(path, data).stream()

    def word(offset):
        return struct.unpack_from(">I", stream, offset)[0]

    def string(offset):
        end = offset + 4 + word(offset)
        return stream[offset + 4:end].decode("ascii"), end

    kind, offset = string(4)
    root, offset = string(offset)
    count = word(offset + 9)
    offset += 13
    objects = []
    for _ in range(count):
        object_type, offset = string(offset)
        name, offset = string(offset)
        objects.append({"type": object_type, "name": name})
    token_offsets = {}
    for token in locale_tokens:
        encoded = token.encode("ascii")
        serialized = struct.pack(">I", len(encoded)) + encoded
        occurrences = [m.start() + 4 for m in re.finditer(re.escape(serialized), stream)]
        if occurrences:
            token_offsets[token] = occurrences
    return {"root_type": kind, "root_name": root, "objects": objects,
            "locale_token_offsets": token_offsets}


def single(value):
    return struct.unpack(">f", struct.pack(">f", value))[0]


def weighted_draws(pool):
    """Count 16-bit samples assigned to each tip by the retail DTA chooser."""
    samples = range(1 << 16)
    for unlocked in range(max(row["min_powerups"] for row in pool) + 1):
        eligible = [row for row in pool if row["min_powerups"] <= unlocked]
        total = 0.0
        for row in eligible:
            total = single(total + row["weight"])

        def choose(sample):
            remaining = single(total * (sample / len(samples)))
            for index, row in enumerate(eligible):
                remaining = single(remaining - row["weight"])
                if remaining < 0:
                    return index
            if remaining == 0:
                return len(eligible) - 1
            raise ValueError(f"No tip for sample {sample} at {unlocked} unlocked Power-ups")

        # The chosen index is monotone in the initial weight. Exact zero
        # continues to the next eligible tip while negative values stop.
        boundaries = [bisect_left(samples, i, key=choose) for i in range(len(eligible))]
        boundaries.append(len(samples))
        counts = {
            row["token"]: stop - start
            for row, start, stop in zip(eligible, boundaries, boundaries[1:])
        }
        if min(counts.values()) <= 0 or sum(counts.values()) != len(samples):
            raise ValueError(f"Unexpected tip reachability at {unlocked} unlocked Power-ups")
        yield {"unlocked_powerups": unlocked, "total_weight": total, "sample_counts": counts}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game", type=Path, default=ROOT / "game")
    parser.add_argument("--build", type=Path, default=ROOT / "out/build/win-amd64-release")
    parser.add_argument("--out", type=Path, default=ROOT / "out/observations/loading-text-inventory")
    parser.add_argument("--references", action="store_true",
                        help="scan effective non-locale DTBs for static loading-token references")
    args = parser.parse_args()
    runner = args.build / "rb_blitz_windows_test_runner.exe"
    inspector = args.build / "rb_blitz_loading_record_inspect.exe"
    base = Archive(args.game / "gen/main_xbox.hdr")
    patch_header = args.game / "ultimate/gen/patch_xbox.hdr"
    patch = Archive(patch_header) if patch_header.is_file() else None
    output = {"archives": {}, "sources": {}, "tip_pool": {}, "weighted_draws": {},
              "powerups": {}, "locales": {}, "scenes": {}}
    if args.references:
        output["script_references"] = {}
        output["unparsed_script_records"] = {}
    script_atoms = {}
    args.out.mkdir(parents=True, exist_ok=True)
    for variant in ("retail", "ultimate") if patch else ("retail",):
        output["archives"][variant] = (
            ["main_xbox.hdr", "ultimate/patch_xbox.hdr"] if variant == "ultimate"
            else ["main_xbox.hdr"]
        )
        sources = output["sources"][variant] = {}
        locales = output["locales"][variant] = {}
        scenes = output["scenes"][variant] = {}
        wanted = OTHER_TOKENS | {"none", "none_desc"}
        variant_dir = args.out / variant
        variant_dir.mkdir(exist_ok=True)

        def source(path):
            archive = patch if variant == "ultimate" and path in patch.entries else base
            data = archive.read(path)
            sources[path] = {
                "archive": "ultimate/patch_xbox.hdr" if archive is patch else "main_xbox.hdr",
                "sha256": hashlib.sha256(data).hexdigest(),
            }
            return data

        def inspect(path, *options, capture_errors=False):
            record = variant_dir / path.replace("/", "_")
            record.write_bytes(source(path))
            stderr = subprocess.PIPE if capture_errors else None
            output = subprocess.check_output([runner, inspector, record, *options], stderr=stderr)
            # The symbol scan needs ASCII tokens only. Some non-locale DTBs
            # also contain legacy text bytes that the inspector writes verbatim.
            return output.decode("utf-8", errors="surrogateescape" if capture_errors else "strict")

        for path in RECORDS:
            decoded = inspect(path)
            name = Path(path).stem
            (variant_dir / f"{name}.txt").write_text(decoded, encoding="utf-8", newline="")
            if name == "loading":
                pool = [
                    {"token": token, "min_powerups": int(threshold),
                     "weight_bits": int(bits),
                     "weight": struct.unpack(">f", struct.pack(">I", int(bits)))[0]}
                    for threshold, token, bits in TIP_ROW.findall(decoded)
                ]
                tips = {f"loading_tip_{i:02d}" for i in range(71)}
                if len(pool) != 70 or {row["token"] for row in pool} != tips - {"loading_tip_15"}:
                    raise ValueError(f"Unexpected {variant} loading tip pool")
                output["tip_pool"][variant] = pool
                output["weighted_draws"][variant] = list(weighted_draws(pool))
            if name == "powerups":
                rows = powerup_rows(decoded)
                output["powerups"][variant] = rows
                for row in rows:
                    wanted.update((row["token"], row["description_token"]))
            if name == "server_connect":
                offline = inspect(path, "--offline")
                (variant_dir / "server_connect_offline.txt").write_text(
                    offline, encoding="utf-8", newline=""
                )
        for locale in LOCALES:
            path = f"ui/locale/{locale}/gen/locale_keep.dtb"
            rows = locale_rows(inspect(path), wanted)
            if tips - rows.keys() or {"loading_wait", "loading_press_button"} - rows.keys():
                raise ValueError(f"Missing authored loading strings in {variant}/{locale}")
            locales[locale] = rows
        for path in SCENES:
            scenes[path] = scene_objects(path, source(path), locales["eng"])
        if args.references:
            references = defaultdict(list)
            unparsed = {}
            wanted_symbols = set(locales["eng"]) | LOADING_ROUTES
            paths = set(base.entries)
            if variant == "ultimate":
                paths.update(patch.entries)
            for path in sorted(paths):
                if not path.endswith(".dtb") or "/locale/" in path:
                    continue
                # Unchanged effective records share their decoded symbols across variants.
                owner = "ultimate" if variant == "ultimate" and path in patch.entries else "retail"
                key = owner, path
                if key not in script_atoms:
                    if path in RECORDS:
                        decoded = (variant_dir / f"{Path(path).stem}.txt").read_text(encoding="utf-8")
                    else:
                        try:
                            decoded = inspect(path, capture_errors=True)
                        except subprocess.CalledProcessError as error:
                            reason = error.stderr.decode("utf-8", errors="replace").strip()
                            script_atoms[key] = reason or f"inspector exit {error.returncode}"
                    if key not in script_atoms:
                        script_atoms[key] = set(SCRIPT_ATOM.findall(decoded))
                atoms = script_atoms[key]
                if isinstance(atoms, str):
                    unparsed[path] = atoms.splitlines()[0]
                    continue
                for token in wanted_symbols & atoms:
                    references[token].append(path)
            output["script_references"][variant] = dict(sorted(references.items()))
            output["unparsed_script_records"][variant] = unparsed
    report = args.out / "inventory.json"
    report.write_text(json.dumps(output, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(report)
    english = args.out / "loading-text-en.md"
    english.write_text("\n".join(english_report(output["locales"])) + "\n", encoding="utf-8")
    print(english)


if __name__ == "__main__":
    main()
