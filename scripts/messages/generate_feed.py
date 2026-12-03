#!/usr/bin/env python3
"""Resolve the project message catalog into the packaged and published feed."""

import argparse
import json
from pathlib import Path
import tomllib


ROOT = Path(__file__).resolve().parents[2]
LOCALES = ("eng", "fre", "deu", "ita", "esl", "ptb")


def catalog_text(catalog, key):
    # A quoted full key and a dotted TOML key produce different tree shapes.
    if key in catalog:
        return catalog[key]
    for part in key.split("."):
        catalog = catalog[part]
    return catalog


def render_feed():
    catalogs = {}
    for locale in LOCALES:
        with (ROOT / "assets/translations" / f"{locale}.toml").open("rb") as handle:
            catalogs[locale] = tomllib.load(handle)
    feed = json.loads((ROOT / "assets/messages/catalog.json").read_text(encoding="utf-8"))
    for message in feed["messages"]:
        prefix = message.pop("text_key")
        fields = ["title", "body"]
        if message.pop("notification", False):
            fields.append("notification")
        translations = {
            locale: {field: catalog_text(catalog, f"{prefix}.{field}") for field in fields}
            for locale, catalog in catalogs.items()
        }
        message.update(translations.pop("eng"))
        message["translations"] = translations
    return json.dumps(feed, ensure_ascii=False, indent=2) + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="check the checked-in feed")
    args = parser.parse_args()
    destination = ROOT / "assets/messages/feed.json"
    try:
        generated = render_feed()
        if args.check:
            if destination.read_text(encoding="utf-8") != generated:
                parser.error("feed.json is stale. Run python -B scripts/messages/generate_feed.py")
        else:
            destination.write_text(generated, encoding="utf-8")
    except (KeyError, OSError, ValueError) as error:
        parser.error(str(error))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
