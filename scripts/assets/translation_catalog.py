# SPDX-License-Identifier: GPL-2.0-only
"""Validate the six translation catalogs and generate their C++ representation."""

import argparse
import collections
import pathlib
import re
import string
import sys
import tomllib


LOCALES = ("eng", "fre", "deu", "ita", "esl", "ptb")
KEY = re.compile(r"(?:ultimate|recomp)(?:\.[a-z0-9_]+)+\Z")
LOADING_OVERRIDES = (pathlib.Path(__file__).resolve().parents[2]
                     / "src/loading/loading_text_overrides.inc")
LOADING_OVERRIDE_ROW = re.compile(
    r'TokenOverride\{"([a-z][a-z0-9_]*)",\s*"(recomp\.loading\.[a-z0-9_]+)"(, true)?\},'
)
LOADING_VARIANT = re.compile(r"(recomp\.loading\.[a-z0-9_]+)\.([a-z0-9_]+)\Z")
LOADING_MODES = {"default", "controller", "keyboard", "mouse", "touch",
                 "touch_inverted", "touch_tilt", "touch_shake"}
LOADING_FIELD = re.compile(
    r"\{(?:input_interface_(?:confirm|cancel|start)|"
    r"input_gameplay_(?:powerup|left|right|note_first|note_second)|touch_overdrive)\}"
)
PRINTF = re.compile(r"%%|%(?:\d+\$)?[-+ #0']*(?:\*|\d+)?(?:\.(?:\*|\d+))?"
                    r"(?:hh|ll|[hljztLI])?[diuoxXfFeEgGaAcspn]")
MARKUP = re.compile(r"</?[A-Za-z][^<>]*>|\[(?:[A-Z][A-Z0-9_]*|/?font[^\]]*)\]")
CATALOG_CALL = re.compile(
    r'localization::(?:Text|Format)\(\s*(?:(?:locale|locale_id)\s*,\s*)?"([^"]+)"')
DISPLAY_LITERAL = re.compile(r'ImGui::(?:TextUnformatted|TextWrapped|Button)\(\s*"([^"]+)"')
LOCALIZED_DISPLAYS = (
    "src/ui/achievements_overlay.cpp",
    "src/ui/menu_music_player.cpp",
    "src/ui/xbox_app_mode.cpp",
)


def format_signature(value):
    fields = tuple((field, spec, conversion)
                   for _, field, spec, conversion in string.Formatter().parse(value)
                   if field is not None)
    if all(field for field, _, _ in fields):
        fields = tuple(sorted(fields))
    return PRINTF.findall(value), fields, collections.Counter(MARKUP.findall(value))


def catalog(path):
    with path.open("rb") as file:
        entries = tomllib.load(file)
    for key, value in entries.items():
        if not KEY.fullmatch(key):
            raise ValueError(f"{path}: invalid translation key {key!r}")
        if not isinstance(value, str) or not value.strip() or "\0" in value:
            raise ValueError(f"{path}: invalid or blank value for {key}")
        if key.startswith("recomp.settings.caption.") and (
            len(value.encode("utf-8")) > 96 or "\n" in value or "\r" in value
        ):
            raise ValueError(f"{path}: settings caption exceeds its text budget: {key}")
        if key.startswith(("recomp.settings.label.", "recomp.settings.choice.")) and (
            len(value.encode("utf-8")) > 28 or "\n" in value or "\r" in value
        ):
            raise ValueError(f"{path}: settings label exceeds its text budget: {key}")
        if variant := LOADING_VARIANT.fullmatch(key):
            base, mode = variant.groups()
            if mode not in LOADING_MODES or (
                f"{base}.default" not in entries and not mode.startswith("touch")
            ):
                raise ValueError(f"{path}: invalid loading variant: {key}")
            if mode.startswith("touch_") and f"{base}.touch" not in entries:
                raise ValueError(f"{path}: missing base touch variant for {key}")
            if len(value.encode("utf-8")) > 384 or "\n" in value or "\r" in value:
                raise ValueError(f"{path}: loading template exceeds its text budget: {key}")
            literal = LOADING_FIELD.sub("", value)
            if any(char in literal for char in "{}<>") or PRINTF.search(literal):
                raise ValueError(f"{path}: invalid field or markup in loading template: {key}")
    return entries


def validate_loading_overrides(path, catalogs):
    tokens = set()
    bases = set()
    for line_number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        line = line.strip()
        if not line or line.startswith("//"):
            continue
        row = LOADING_OVERRIDE_ROW.fullmatch(line)
        if not row:
            raise ValueError(f"{path}:{line_number}: invalid loading text override")
        token, base, touch_only = row.groups()
        if token in tokens or base in bases:
            raise ValueError(f"{path}:{line_number}: duplicate loading override for {token}/{base}")
        tokens.add(token)
        bases.add(base)
        key = f"{base}.touch" if touch_only else f"{base}.default"
        for locale, entries in zip(LOCALES, catalogs):
            if key not in entries or (not touch_only and LOADING_FIELD.search(entries[key])):
                raise ValueError(f"{path}:{line_number}: {token} has an invalid or missing {locale}/{key}")
            if touch_only and any(f"{base}.{mode}" in entries
                                  for mode in ("default", "controller", "keyboard", "mouse")):
                raise ValueError(f"{path}:{line_number}: {token} accepts only touch variants")


def validate(directory):
    catalogs = [catalog(directory / f"{locale}.toml") for locale in LOCALES]
    english = catalogs[0]
    if not english:
        raise ValueError("the English catalog is empty")
    for locale, entries in zip(LOCALES, catalogs):
        missing = sorted(english.keys() - entries.keys())
        extra = sorted(entries.keys() - english.keys())
        if missing or extra:
            raise ValueError(f"{locale}: missing keys {missing}, extra keys {extra}")
        for key, value in entries.items():
            if format_signature(value) != format_signature(english[key]):
                raise ValueError(f"{locale}: format or guest markup mismatch for {key}")
    validate_loading_overrides(LOADING_OVERRIDES, catalogs)
    return catalogs


def check_sources(root, english):
    for tree in ("src", "installer"):
        for file in (root / tree).rglob("*"):
            if file.suffix not in {".cpp", ".h", ".mm"} or not file.is_file():
                continue
            source = file.read_text(encoding="utf-8-sig")
            for key in CATALOG_CALL.findall(source):
                if KEY.fullmatch(key) and key not in english:
                    raise ValueError(f"{file}: unknown translation key {key}")
    for path in LOCALIZED_DISPLAYS:
        source = (root / path).read_text(encoding="utf-8-sig")
        for label in DISPLAY_LITERAL.findall(source):
            if not label.startswith("##"):
                raise ValueError(f"{path}: use a catalog key for display text {label!r}")


def cpp_string(value):
    # Octal escapes are exactly three digits and keep generated source ASCII.
    return '"' + "".join(
        chr(byte) if 32 <= byte <= 126 and byte not in (34, 92) else f"\\{byte:03o}"
        for byte in value.encode("utf-8")
    ) + '"'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--catalog-dir", type=pathlib.Path, required=True)
    parser.add_argument("--output", type=pathlib.Path)
    parser.add_argument("--source-root", type=pathlib.Path)
    args = parser.parse_args()
    try:
        catalogs = validate(args.catalog_dir)
        if args.source_root:
            check_sources(args.source_root, catalogs[0])
        if args.output:
            lines = ["// Generated by scripts/assets/translation_catalog.py"]
            for key in sorted(catalogs[0]):
                values = ", ".join(cpp_string(entries[key]) for entries in catalogs)
                lines.append(f"  {{{cpp_string(key)}, {{{values}}}}},")
            args.output.parent.mkdir(parents=True, exist_ok=True)
            args.output.write_text("\n".join(lines) + "\n", encoding="ascii")
    except (OSError, ValueError) as error:
        print(error, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
