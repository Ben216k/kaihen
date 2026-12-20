#!/usr/bin/env python3
# SPDX-License-Identifier: ISC
"""Makes palette.bin, the UI colors that LayeredFS applies, from a theme.

  palette.py list <palettes> [name]               every color's name and current value
  palette.py build <palettes> <theme.ini> [out]   writes palette.bin

<palettes> is the folder that holds Black.buip, White.buip, BlackHc.buip and WhiteHc.buip:
Layout2/Palettes in the HOME Menu's RomFS (0400000000001000). Only the palettes that the theme
names have to be there. Use the files of the firmware on the console: a palette with another ID
is not patched.

A theme has a section per palette and a line per color, in sRGB:

  [Black]
  Bg = #1b2129
  Cursor = #e8915a
"""
import argparse
import configparser
import os
import struct
import sys

MAGIC, VERSION = 0x4C41504B, 1     # KAIHEN_PALETTE_MAGIC and _VERSION in libkaihen's protocol.h
MAX_SETS, MAX_COLORS = 8, 640      # ../layeredfs/palette_patch.hpp


def fail(message):
    sys.exit(f"palette.py: {message}")


def u64(data, offset):
    return struct.unpack_from("<Q", data, offset)[0]


class Palette:
    """A .buip file: BFFH holding Nintendo.Ui.ResModels.PaletteResData."""

    def __init__(self, folder, name):
        path = os.path.join(folder, name + ".buip")
        if not os.path.isfile(path):
            fail(f"there is no {name}.buip in {folder}")
        with open(path, "rb") as file:
            data = file.read()
        block = data.find(b"UIP\0")
        if data[:4] != b"BFFH" or block < 0:
            fail(f"{path} is not a palette file")
        self.id_offset = block + 0x10
        self.id = u64(data, self.id_offset)
        names, values = u64(data, block + 0x18), u64(data, block + 0x20)
        count = struct.unpack_from("<I", data, block + 0x30)[0]
        self.colors = {}           # name: (file offset, linear RGB)
        for i in range(count):
            start = u64(data, names + 8 * i)
            name = data[start:data.index(b"\0", start)].decode()
            offset = u64(data, values + 8 * i)
            self.colors[name] = (offset, struct.unpack_from("<3f", data, offset))


def to_linear(byte):
    c = byte / 255
    return c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4


def to_srgb(c):
    c = max(0.0, min(1.0, c))
    return round(255 * (12.92 * c if c <= 0.0031308 else 1.055 * c ** (1 / 2.4) - 0.055))


def parse_color(text):
    digits = text.strip().removeprefix("#")
    try:
        rgb = bytes.fromhex(digits)
    except ValueError:
        rgb = b""
    return rgb if len(digits) == 6 and len(rgb) == 3 else None


def list_colors(args):
    for name, (_, rgb) in Palette(args.palettes, args.name).colors.items():
        print(f"{name:42} #" + "".join(f"{to_srgb(c):02x}" for c in rgb))


def build(args):
    theme = configparser.ConfigParser(comment_prefixes=(";", "//"), inline_comment_prefixes=(";",),
                                      interpolation=None)
    theme.optionxform = str        # color names are case-sensitive
    try:
        with open(args.theme, encoding="utf-8") as file:
            theme.read_file(file)
    except (OSError, configparser.Error) as error:
        fail(error)
    sets, colors = [], []
    for section in theme.sections():
        palette = Palette(args.palettes, section)
        first = len(colors)
        for name, value in theme[section].items():
            if name not in palette.colors:
                fail(f"{section} has no color {name}; `list` shows them")
            rgb = parse_color(value)
            if rgb is None:
                fail(f"{section} {name} = {value}: colors are #rrggbb")
            colors.append(struct.pack("<I3f", palette.colors[name][0], *map(to_linear, rgb)))
        sets.append(struct.pack("<QIHH", palette.id, palette.id_offset, first, len(colors) - first))
    if len(sets) > MAX_SETS or len(colors) > MAX_COLORS:
        fail(f"a theme has at most {MAX_SETS} palettes and {MAX_COLORS} colors")
    with open(args.out, "wb") as file:
        file.write(struct.pack("<IIII", MAGIC, VERSION, len(sets), 0))
        file.write(b"".join(sets).ljust(16 * MAX_SETS, b"\0"))
        file.write(b"".join(colors).ljust(16 * MAX_COLORS, b"\0"))
    print(f"{args.out}: {len(colors)} colors in {len(sets)} palettes")


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(required=True)
    command = commands.add_parser("list")
    command.add_argument("palettes")
    command.add_argument("name", nargs="?", default="Black")
    command.set_defaults(run=list_colors)
    command = commands.add_parser("build")
    command.add_argument("palettes")
    command.add_argument("theme")
    command.add_argument("out", nargs="?", default="palette.bin")
    command.set_defaults(run=build)
    args = parser.parse_args()
    args.run(args)


if __name__ == "__main__":
    main()
