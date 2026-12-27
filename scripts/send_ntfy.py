"""Send an optional development notification from a host without PowerShell."""

import argparse
from http.client import HTTPException
import json
import os
from pathlib import Path
import re
import sys
from urllib.parse import urlsplit
from urllib.request import HTTPRedirectHandler, Request, build_opener


class NoRedirect(HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        return None


def send_notification(title: str, message: str) -> None:
    try:
        destination = os.environ.get("NTFY_URL")
        if destination is None:
            config = Path(__file__).resolve().parent.parent / ".env"
            if config.is_file():
                for line in config.read_text(encoding="utf-8-sig").splitlines():
                    if match := re.fullmatch(r"\s*NTFY_URL\s*=\s*(.*?)\s*", line):
                        destination = match[1].strip("\"'")
        if not destination or not destination.strip():
            return
        if re.fullmatch(r"/[\w-]+", destination):
            destination = f"https://ntfy.sh{destination}"
        url = urlsplit(destination)
        if (url.scheme not in ("http", "https") or not url.hostname or "@" in url.netloc
                or not re.fullmatch(r"/[\w-]+", url.path) or "?" in destination or "#" in destination):
            raise ValueError("Invalid ntfy topic URL")
        if len(title.encode("utf-8")) > 1024 or len(message.encode("utf-8")) > 4096:
            raise ValueError("The ntfy title or message exceeds the byte limit")
        payload = json.dumps({"topic": url.path[1:], "title": title, "message": message},
                             ensure_ascii=False).encode("utf-8")
        request = Request(f"{url.scheme}://{url.netloc}", data=payload,
                          headers={"Content-Type": "application/json; charset=utf-8"})
        with build_opener(NoRedirect()).open(request, timeout=5):
            pass
    except (OSError, ValueError, HTTPException):
        print("Warning: Could not send the ntfy notification. Check NTFY_URL, connectivity, and message size.",
              file=sys.stderr)


def notify_build(label: str, exit_code: int, detail: str = "") -> None:
    status = "failed" if exit_code else "completed"
    message = f"Rock Band Blitz {label} {status}."
    if exit_code:
        message += " See the build output for details."
    elif detail:
        message += f" {detail}"
    send_notification(f"{label} {status}", message)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("title")
    parser.add_argument("message")
    args = parser.parse_args()
    send_notification(args.title, args.message)
