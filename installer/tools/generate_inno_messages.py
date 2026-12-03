#!/usr/bin/env python3
"""Write Inno Setup language overrides from the game translation catalogs."""

import argparse
from pathlib import Path
import re
import tomllib


ROOT = Path(__file__).resolve().parents[2]
LANGUAGES = {
    "eng": "english", "fre": "french", "deu": "german", "ita": "italian",
    "esl": "spanish", "ptb": "brazilianportuguese",
}
BUILT_IN = {
    "welcome_title": "WelcomeLabel1",
    "welcome_body": "WelcomeLabel2",
    "shortcuts": "WizardSelectTasks",
    "shortcuts_description": "SelectTasksDesc",
    "shortcuts_instructions": "SelectTasksLabel2",
}
PREFIX = "recomp.setup.windows."


def windows_text(catalog):
    table = catalog.get("recomp", {}).get("setup", {}).get("windows", {})
    return table | {key.removeprefix(PREFIX): text for key, text in catalog.items()
                    if key.startswith(PREFIX)}


def format_text(text):
    return re.sub(r"\{([0-8])\}", lambda m: f"%{int(m[1]) + 1}", text.replace("\n", "%n"))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    options = parser.parse_args()
    tasks = []
    messages = []
    try:
        script = (ROOT / "installer/setup.iss").read_text(encoding="utf-8")
        required = set(re.findall(r"CustomMessage\('([a-z_]+)'\)", script))
        required.update(re.findall(r"\{cm:([a-z_]+)\}", script))
        required.update(BUILT_IN)
        for locale, language in LANGUAGES.items():
            source = ROOT / "assets/translations" / f"{locale}.toml"
            with source.open("rb") as handle:
                catalog = windows_text(tomllib.load(handle))
            missing = required - catalog.keys()
            if missing:
                parser.error(f"{source.name}: missing Windows setup keys: {', '.join(sorted(missing))}")
            for key, text in sorted(catalog.items()):
                if key in BUILT_IN:
                    messages.append(f"{language}.{BUILT_IN[key]}={format_text(text)}")
                else:
                    tasks.append(f"{language}.{key}={format_text(text)}")
        options.output.parent.mkdir(parents=True, exist_ok=True)
        options.output.write_text("\n".join(["[Messages]", *messages, "",
                                               "[CustomMessages]", *tasks, ""]), encoding="utf-8-sig")
    except (OSError, ValueError) as error:
        parser.error(str(error))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
