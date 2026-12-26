"""Check Xbox launch assets and, optionally, the startup handoff in a cold-boot log."""

import argparse
import struct
import xml.etree.ElementTree as ET
from zipfile import ZipFile


def check_package(package):
    with ZipFile(package) as archive:
        manifest = ET.fromstring(archive.read("AppxManifest.xml"))
        splash = manifest.find(".//{http://schemas.microsoft.com/appx/manifest/uap/windows10}SplashScreen")
        if splash is None or splash.attrib.get("Image") != r"Assets\SplashScreen.png":
            raise ValueError("the game manifest does not reference the shell splash")
        for name, size in {
            "SplashScreen.png": (620, 300),
            "SplashScreen.scale-200.png": (1240, 600),
            "StartupArtwork.png": (1920, 1080),
            "StartupArtwork.scale-200.png": (3840, 2160),
        }.items():
            with archive.open("Assets/" + name) as image:
                header = image.read(24)
            if (len(header) != 24 or header[:16] != b"\x89PNG\r\n\x1a\n\0\0\0\rIHDR"
                    or struct.unpack(">II", header[16:]) != size):
                raise ValueError(f"{name} must be a {size[0]}x{size[1]} PNG")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("package")
    parser.add_argument("--log", type=argparse.FileType(encoding="utf-8", errors="replace"),
                        help="game.log from one cold launch with game files present")
    args = parser.parse_args()
    try:
        check_package(args.package)
        if args.log:
            with args.log as log:
                lines = log.read()
            start = lines.find("xbox_startup_artwork: prepared ")
            if start < 0 or lines.find("xbox_startup_artwork: handed off to guest output", start) < 0:
                raise ValueError("the log does not record splash preparation followed by guest handoff")
    except (KeyError, ValueError) as error:
        parser.exit(1, f"{error}\n")
    print("Xbox startup artwork checks passed")


if __name__ == "__main__":
    main()
