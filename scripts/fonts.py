#!/usr/bin/env python3
# Converts the fonts listed in src/display/fonts/fonts.json into Adafruit GFX
# font headers in the same directory, and copies their license texts to
# src/display/fonts/licenses. Run it by hand after changing the list, the
# build only uses the generated headers:
#
#   nix-shell -p freetype pkg-config gcc --run 'python3 scripts/fonts.py'
#
# The sources are downloaded, the fontconvert tool of the Adafruit GFX
# library (installed by PlatformIO) is built with 72 DPI, so a size is a
# height in pixels, and converts them. Each glyph is then trimmed to its
# lit pixels: bitmap fonts come with blank rows and columns around their
# glyphs, which would throw off centering the text using getTextBounds.
# The built-in 5x7 font of the library is converted the same way, it is
# covered by the license of the library.

import glob
import io
import json
import os
import re
import subprocess
import tarfile
import tempfile
import urllib.request
import zipfile

PROJECT_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FONTS_DIR = os.path.join(PROJECT_DIR, "src", "display", "fonts")
LICENSES_DIR = os.path.join(FONTS_DIR, "licenses")


def download(url):
    with urllib.request.urlopen(url, timeout=60) as response:
        return response.read()


def extract(data, url, directory):
    """Unpacks an archive, or stores a single file under its name"""
    if url.endswith((".tar.gz", ".tgz")):
        with tarfile.open(fileobj=io.BytesIO(data)) as archive:
            archive.extractall(directory, filter="data")
    elif url.endswith(".zip"):
        with zipfile.ZipFile(io.BytesIO(data)) as archive:
            for member in archive.namelist():
                path = os.path.realpath(os.path.join(directory, member))
                if not path.startswith(os.path.realpath(directory) + os.sep):
                    raise SystemExit("Unsafe path in %s: %s" % (url, member))
            archive.extractall(directory)
    else:
        with open(os.path.join(directory, os.path.basename(url)), "wb") as f:
            f.write(data)


def gfx_library():
    libraries = glob.glob(os.path.join(
        PROJECT_DIR, ".pio", "libdeps", "*", "Adafruit GFX Library"))
    if not libraries:
        raise SystemExit("Adafruit GFX Library is not installed, build the "
                         "firmware once first")
    return libraries[0]


def classic_glyphs():
    """The built-in 5x7 font of the Adafruit GFX library as glyphs, so it
    can be scaled and centered like the others. Its rows are 0 (top) to 7,
    the baseline is below row 6."""
    with open(os.path.join(gfx_library(), "glcdfont.c")) as f:
        data = [int(x, 16) for x in re.findall(r"0x[0-9A-Fa-f]{2}", f.read().split("font[]")[1])]
    glyphs = {}
    for code in range(0x20, 0x7F):
        pixels = {(column, row) for column in range(5) for row in range(8)
                  if data[code * 5 + column] & (1 << row)}
        glyphs[code] = {"x_advance": 6, "x_offset": 0, "y_offset": -7, "pixels": pixels}
    return glyphs, 8


def build_fontconvert(directory):
    library = gfx_library()
    sources = [os.path.join(library, "fontconvert", "fontconvert.c")]
    with open(sources[0]) as f:
        code = f.read()
    code = re.sub(r"#define DPI \d+", "#define DPI 72", code)
    code = code.replace('"../gfxfont.h"', '"%s"' % os.path.join(library, "gfxfont.h"))
    source = os.path.join(directory, "fontconvert.c")
    with open(source, "w") as f:
        f.write(code)
    tool = os.path.join(directory, "fontconvert")
    flags = subprocess.run(["pkg-config", "--cflags", "--libs", "freetype2"],
                           check=True, capture_output=True, text=True).stdout.split()
    subprocess.run(["gcc", "-O2", source, "-o", tool] + flags, check=True)
    return tool


def parse(header):
    """Glyphs of a fontconvert header with their lit pixels"""
    header = re.sub(r"/\*.*?\*/|//[^\n]*", "", header, flags=re.S)
    bitmaps = [int(x, 16) for x in re.findall(r"0x[0-9A-Fa-f]{2}", re.search(
        r"Bitmaps\[\]\s*PROGMEM\s*=\s*\{(.*?)\};", header, re.S).group(1))]
    entries = re.findall(r"\{\s*(-?\d+),\s*(-?\d+),\s*(-?\d+),\s*(-?\d+),\s*(-?\d+),\s*(-?\d+)\s*\}",
                         re.search(r"Glyphs\[\]\s*PROGMEM\s*=\s*\{(.*?)\};", header, re.S).group(1))
    tail = re.search(r"GFXfont\s+\w+\s*PROGMEM\s*=\s*\{(.*?)\};", header, re.S).group(1)
    first, _, y_advance = (int(n, 0) for n in
                           re.findall(r"0x[0-9A-Fa-f]+|\b\d+\b", tail.split(",", 2)[2])[:3])
    glyphs = {}
    for i, entry in enumerate(entries):
        offset, width, height, x_advance, x_offset, y_offset = (int(v) for v in entry)
        bit, pixels = offset * 8, set()
        for y in range(height):
            for x in range(width):
                if bitmaps[bit >> 3] & (0x80 >> (bit & 7)):
                    pixels.add((x, y))
                bit += 1
        glyphs[first + i] = {"x_advance": x_advance, "x_offset": x_offset,
                             "y_offset": y_offset, "pixels": pixels}
    return glyphs, y_advance


def trim(glyph):
    """Width, height, offsets and pixels of the box around the lit pixels"""
    pixels = glyph["pixels"]
    if not pixels:
        return 0, 0, 0, 0, set()
    left = min(x for x, _ in pixels)
    top = min(y for _, y in pixels)
    width = max(x for x, _ in pixels) - left + 1
    height = max(y for _, y in pixels) - top + 1
    return (width, height, glyph["x_offset"] + left, glyph["y_offset"] + top,
            {(x - left, y - top) for x, y in pixels})


def header(name, glyphs, y_advance, source, size):
    first, last = min(glyphs), max(glyphs)
    data, lines = bytearray(), []
    for code in range(first, last + 1):
        width, height, x_offset, y_offset, pixels = trim(glyphs[code])
        offset, value, bits = len(data), 0, 0
        for y in range(height):
            for x in range(width):
                value = value << 1 | ((x, y) in pixels)
                bits += 1
                if bits == 8:
                    data.append(value)
                    value, bits = 0, 0
        if bits:
            data.append(value << (8 - bits))
        character = chr(code) if code != 0x5C else "backslash"
        lines.append("    {%d, %d, %d, %d, %d, %d},  // 0x%02X %s" % (
            offset, width, height, glyphs[code]["x_advance"], x_offset,
            y_offset, code, character))
    values = ["0x%02X" % b for b in data] or ["0x00"]
    out = ["// Generated by scripts/fonts.py from %s at %d px, see fonts.json" % (source, size),
           "// and licenses/ for its license. Do not edit.",
           "", "#pragma once", "", "#include <Adafruit_GFX.h>", "",
           "const uint8_t %sBitmaps[] PROGMEM = {" % name]
    out += ["    " + ", ".join(values[i:i + 12]) + "," for i in range(0, len(values), 12)]
    out += ["};", "", "const GFXglyph %sGlyphs[] PROGMEM = {" % name] + lines + ["};", ""]
    out.append("const GFXfont %s PROGMEM = {(uint8_t *)%sBitmaps, (GFXglyph *)%sGlyphs, 0x%02X, 0x%02X, %d};"
               % (name, name, name, first, last, y_advance))
    size_bytes = len(data) + 7 * (last - first + 1) + 10
    out += ["", "// Approx. %d bytes" % size_bytes, ""]
    return "\n".join(out), size_bytes


def main():
    with open(os.path.join(FONTS_DIR, "fonts.json")) as f:
        sources = json.load(f)["sources"]
    os.makedirs(LICENSES_DIR, exist_ok=True)
    with tempfile.TemporaryDirectory() as work:
        tool = build_fontconvert(work)
        for source in sources:
            if source.get("builtin") == "glcdfont":
                glyphs, y_advance = classic_glyphs()
                for font in source["fonts"]:
                    text, size = header(font["name"], glyphs, y_advance, "glcdfont.c", 8)
                    with open(os.path.join(FONTS_DIR, font["name"] + ".h"), "w") as f:
                        f.write(text)
                    print("%-22s %6d bytes" % (font["name"], size))
                continue
            directory = os.path.join(work, re.sub(r"\W", "_", source["name"]))
            os.makedirs(directory)
            extract(download(source["download"]), source["download"], directory)
            if "license_download" in source:
                license_text = download(source["license_download"])
            else:
                with open(os.path.join(directory, source["license_file"]), "rb") as f:
                    license_text = f.read()
            with open(os.path.join(LICENSES_DIR, re.sub(r"\W", "", source["name"]) + ".txt"), "wb") as f:
                f.write(license_text)
            for font in source["fonts"]:
                converted = subprocess.run(
                    [tool, os.path.join(directory, font["file"]), str(font["size"])],
                    check=True, capture_output=True, text=True).stdout
                glyphs, y_advance = parse(converted)
                text, size = header(font["name"], glyphs, y_advance,
                                    os.path.basename(font["file"]), font["size"])
                with open(os.path.join(FONTS_DIR, font["name"] + ".h"), "w") as f:
                    f.write(text)
                print("%-22s %6d bytes" % (font["name"], size))


if __name__ == "__main__":
    main()
