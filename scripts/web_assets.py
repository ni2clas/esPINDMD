# Embeds the web interface into the firmware.
#
# Gzips web/index.html and the license page generated from web/licenses.html
# into a C++ header in the build directory, which are served as is by the web
# server. The style of the Wi-Fi setup portal, web/portal.html, is added
# uncompressed, as the portal inserts it into its own pages. The logos and
# the favicon from assets/logo are inlined. The header is only rewritten if
# a page changed, so unchanged pages don't trigger a rebuild.
#
# The license page lists every component built into the firmware of this
# environment with its license text: esPINDMD, the vendored and the
# installed libraries, the converted fonts, the Arduino core and ESP-IDF.
# The build fails if a license text is missing, so no firmware is built
# without them.

import base64
import gzip
import hashlib
import html
import json
import os
import re
import sys

Import("env")

project_dir = env["PROJECT_DIR"]
sys.path.insert(0, os.path.join(project_dir, "scripts"))
from espindmd_version import get_version, source_url  # noqa: E402

target_dir = os.path.join(env.subst("$BUILD_DIR"), "generated")
target = os.path.join(target_dir, "WebAssets.hpp")
logo_dir = os.path.join(project_dir, "assets", "logo")

LICENSE_FILE = re.compile(r"^(licen[cs]e|copying)(\.(txt|md))?$", re.IGNORECASE)


def data_uri(name):
    with open(os.path.join(logo_dir, name), "rb") as f:
        return b"data:image/png;base64," + base64.b64encode(f.read())


def svg_uri(name):
    with open(os.path.join(logo_dir, name), "rb") as f:
        return b"data:image/svg+xml;base64," + base64.b64encode(f.read().strip())


def read_page(name):
    with open(os.path.join(project_dir, "web", name), "rb") as f:
        page = f.read()
    # The logos are inlined, so each page stays a single file
    page = page.replace(b"%FAVICON%", svg_uri("favicon.svg"))
    page = page.replace(b"%LOGO_LIGHT%", data_uri("logo-light.png"))
    return page.replace(b"%LOGO_DARK%", data_uri("logo-dark.png"))


def read_text(path):
    with open(path, encoding="utf-8", errors="replace") as f:
        return f.read()


def find_license(directory):
    for name in sorted(os.listdir(directory)):
        if LICENSE_FILE.match(name):
            return os.path.join(directory, name)
    return None


def detect_license(text):
    """SPDX name of a license text, for libraries that don't declare it"""
    if "GNU GENERAL PUBLIC LICENSE" in text and "Version 3" in text:
        return "GPL-3.0"
    if "GNU LESSER GENERAL PUBLIC LICENSE" in text:
        return "LGPL-2.1"
    if "Apache License" in text and "Version 2.0" in text:
        return "Apache-2.0"
    if "Permission is hereby granted, free of charge" in text:
        return "MIT"
    if "Redistribution and use in source and binary forms" in text:
        return "BSD"
    return "See license text"


def library_info(directory):
    """Name, version and declared license of an installed library"""
    name = os.path.basename(directory)
    version, license_name = "", None
    manifest = os.path.join(directory, "library.json")
    properties = os.path.join(directory, "library.properties")
    if os.path.exists(manifest):
        with open(manifest, encoding="utf-8") as f:
            data = json.load(f)
        name = data.get("name", name)
        version = data.get("version", "")
        license_name = data.get("license")
    if os.path.exists(properties):
        for line in read_text(properties).splitlines():
            key, _, value = line.partition("=")
            if key == "name" and not os.path.exists(manifest):
                name = value.strip()
            elif key == "version" and not version:
                version = value.strip()
    return name, version, license_name


def ignored_libraries():
    value = env.GetProjectOption("lib_ignore", "")
    if isinstance(value, str):
        value = re.split(r"[,\n]", value)
    return {v.strip() for v in value if v.strip()}


def idf_versions_files(platform, mcu):
    """The versions.txt files of the ESP-IDF libraries precompiled for the
    chip: Arduino core 3 has a package per chip, core 4 one package with a
    directory per chip"""
    candidates = [
        ("framework-arduinoespressif32-%s-libs" % mcu, ""),
        ("framework-arduinoespressif32-libs", mcu),
    ]
    for package, subdir in candidates:
        # Unknown packages raise instead of returning nothing
        try:
            libs_dir = platform.get_package_dir(package)
        except KeyError:
            continue
        if not libs_dir:
            continue
        path = os.path.join(libs_dir, subdir, "versions.txt")
        if os.path.exists(path):
            yield path


def collect_components():
    """Components of the firmware as (name, version, license, url, text)"""
    components = []

    def add(name, version, license_name, url, path, note=""):
        if not path or not os.path.exists(path):
            sys.stderr.write("esPINDMD: No license text found for %s\n" % name)
            env.Exit(1)
        text = read_text(path)
        components.append({
            "name": name, "version": version, "url": url, "note": note,
            "license": license_name or detect_license(text), "text": text,
        })

    version = get_version(project_dir)
    add("esPINDMD", version, "Apache-2.0", source_url(version),
        os.path.join(project_dir, "LICENSE"))

    # Libraries shipped with the project, e.g. the modified SM16380_DMA
    ignored = ignored_libraries()
    lib_dir = os.path.join(project_dir, "lib")
    for entry in sorted(os.listdir(lib_dir)):
        directory = os.path.join(lib_dir, entry)
        if not os.path.isdir(directory) or entry in ignored:
            continue
        name, lib_version, license_name = library_info(directory)
        url = source_url(version)
        url = url + "/lib/" + entry if "/tree/" in url else url
        add(name, lib_version + " (modified)", license_name, url,
            find_license(directory),
            "Modified copy, the changes are listed in lib/%s/README.md" % entry)

    # Fonts converted into the firmware by scripts/fonts.py, the built-in
    # font of the Adafruit GFX library is covered by the library below
    fonts_dir = os.path.join(project_dir, "src", "display", "fonts")
    with open(os.path.join(fonts_dir, "fonts.json"), encoding="utf-8") as f:
        font_sources = json.load(f)["sources"]
    for font in font_sources:
        if font.get("builtin"):
            continue
        note = "Converted to a bitmap font"
        if font.get("shown_as"):
            note += ", shown as " + html.escape(font["shown_as"])
        add(font["name"] + " font", font["version"], font["license"],
            font["url"], os.path.join(fonts_dir, "licenses",
                                      re.sub(r"\W", "", font["name"]) + ".txt"),
            note)

    # Libraries installed by PlatformIO for this environment
    libdeps = os.path.join(env.subst("$PROJECT_LIBDEPS_DIR"), env["PIOENV"])
    if not os.path.isdir(libdeps):
        sys.stderr.write("esPINDMD: The libraries are not installed yet, "
                         "their licenses are missing\n")
        env.Exit(1)
    for entry in sorted(os.listdir(libdeps), key=str.lower):
        directory = os.path.join(libdeps, entry)
        if not os.path.isdir(directory) or entry in ignored:
            continue
        name, lib_version, license_name = library_info(directory)
        add(name, lib_version, license_name, "", find_license(directory))

    # The Arduino core including its libraries, e.g. WiFi or WebServer
    platform = env.PioPlatform()
    arduino_dir = platform.get_package_dir("framework-arduinoespressif32")
    with open(os.path.join(arduino_dir, "package.json"), encoding="utf-8") as f:
        arduino = json.load(f)
    add("Arduino core for the ESP32", arduino.get("version", ""),
        arduino.get("license", "LGPL-2.1-or-later"),
        "https://github.com/espressif/arduino-esp32",
        os.path.join(project_dir, "licenses", "LGPL-2.1.txt"))

    # ESP-IDF, precompiled by the Arduino core for each chip
    mcu = env.BoardConfig().get("build.mcu", "esp32")
    idf_version = ""
    for versions in idf_versions_files(platform, mcu):
        for line in read_text(versions).splitlines():
            if line.startswith("esp-idf:"):
                idf_version = line.split(":", 1)[1].split()[0]
        if idf_version:
            break
    idf_url = "https://github.com/espressif/esp-idf"
    add("ESP-IDF", idf_version, "Apache-2.0", idf_url,
        os.path.join(project_dir, "LICENSE"),
        "Includes third party components under their own licenses, e.g. "
        "Mbed TLS, lwIP and FreeRTOS, see <a href=\"%s/blob/%s/docs/en/COPYRIGHT.rst\">"
        "their list</a>" % (idf_url, idf_version or "master"))
    return version, components


def license_page():
    version, components = collect_components()
    rows, groups = [], {}
    for c in components:
        # Identical texts are shown once, e.g. the Apache License
        key = hashlib.sha256(" ".join(c["text"].split()).encode()).hexdigest()
        groups.setdefault(key, []).append(c)
        name = html.escape(c["name"])
        if c["url"]:
            name = '<a href="%s">%s</a>' % (html.escape(c["url"]), name)
        if c["note"]:
            name += "<br><small>%s</small>" % c["note"]
        rows.append("<tr><td>%s</td><td>%s</td><td>%s</td></tr>" % (
            name, html.escape(c["version"]), html.escape(c["license"])))

    texts = []
    for group in groups.values():
        names = ", ".join(html.escape(c["name"]) for c in group)
        texts.append(
            "<details><summary>%s <small>%s</small></summary><pre>%s</pre></details>"
            % (html.escape(group[0]["license"]), names,
               html.escape(group[0]["text"].strip())))

    copyleft = [c for c in components if c["license"].startswith("GPL")]
    notice = ""
    if copyleft:
        notice = (
            "<p>This firmware includes %s, licensed under the %s. The firmware "
            "as a whole is therefore distributed under the terms of the "
            "GPL-3.0-or-later, while the esPINDMD sources themselves are "
            "licensed under the Apache License 2.0. The complete corresponding "
            "source code is available at the link above, free of charge.</p>"
            % (", ".join(html.escape(c["name"]) for c in copyleft),
               html.escape(copyleft[0]["license"])))

    page = read_page("licenses.html").decode()
    page = (page.replace("%VERSION%", html.escape(version))
            .replace("%ENVIRONMENT%", html.escape(env["PIOENV"]))
            .replace("%SOURCE_URL%", html.escape(source_url(version)))
            .replace("%COMBINED_NOTICE%", notice)
            .replace("%COMPONENT_ROWS%", "".join(rows))
            .replace("%LICENSE_TEXTS%", "".join(texts)))
    return page.encode()


def portal_head():
    """The head element of the Wi-Fi setup portal, without the comments and
    the indentation, as it is sent uncompressed with every page"""
    text = read_page("portal.html").decode()
    text = re.sub(r"<!--.*?-->", "", text, flags=re.S)
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    text = re.sub(r"\s*\n\s*", "", text)
    return text


def c_string(name, text):
    return 'constexpr char %s[] = R"espindmd(%s)espindmd";\n' % (name, text)


def c_array(name, data):
    lines = []
    for i in range(0, len(data), 16):
        lines.append("  " + ", ".join("0x%02x" % b for b in data[i:i + 16]) + ",")
    return "constexpr uint8_t %s[] = {\n%s\n};\n" % (name, "\n".join(lines))


# mtime 0 keeps the output identical for identical input
index = gzip.compress(read_page("index.html"), compresslevel=9, mtime=0)
licenses = gzip.compress(license_page(), compresslevel=9, mtime=0)
portal = portal_head()

header = (
    "// Generated by scripts/web_assets.py from web/, do not edit\n"
    "#pragma once\n\n"
    "#include <cstdint>\n\n"
    "namespace network::web::assets {\n\n"
    + c_array("INDEX_HTML_GZ", index) + "\n"
    + c_array("LICENSES_HTML_GZ", licenses) + "\n"
    "// Head element of the Wi-Fi setup portal, from web/portal.html\n"
    + c_string("PORTAL_HEAD", portal) + "\n"
    "}  // namespace network::web::assets\n"
)

os.makedirs(target_dir, exist_ok=True)
current = None
if os.path.exists(target):
    with open(target) as f:
        current = f.read()
if current != header:
    with open(target, "w") as f:
        f.write(header)
print("esPINDMD web interface: %d bytes gzipped, licenses %d bytes gzipped, "
      "setup portal style %d bytes" % (len(index), len(licenses), len(portal)))

env.Append(CPPPATH=[target_dir])
