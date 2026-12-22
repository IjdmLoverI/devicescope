"""Collects the licence texts of the third-party parts inside the Qt libraries that DeviceScope ships.

collect-qt-licenses.py <source of qtbase> <file to write>

A binary installation of Qt names these parts but has no texts, so they come from the source code of
the same version. Run it again when the version of Qt changes, and read what it prints."""

import json
import pathlib
import re
import sys

source, target = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2])

# Parts of modules, platforms and tools that are not in the package.
LEFT_OUT = (
    "src/testlib", "src/testinternal", "src/corelib/kernel", "src/tools", "src/dbus", "src/3rdparty/catch2", "src/3rdparty/android",
    "src/3rdparty/gradle", "src/3rdparty/xcb", "src/3rdparty/iaccessible2",
    "src/3rdparty/icu4c", "src/3rdparty/wasm",
    "src/plugins/platforms/xcb", "src/plugins/platforms/cocoa", "src/plugins/platforms/android",
)


def parts(folder):
    for file in sorted(folder.rglob("qt_attribution.json")):
        place = file.parent.relative_to(source).as_posix()
        entries = json.loads(file.read_text(encoding="utf-8"), strict=False)
        for entry in entries if isinstance(entries, list) else [entries]:
            yield file.parent, place, entry


def listed(entry, one, many):
    value = entry.get(many) or entry.get(one) or []
    return value if isinstance(value, list) else [value]


kept, texts = [], {}
for folder, place, entry in parts(source / "src"):
    title = f"{entry['Name']} {entry.get('Version', '')}".strip()
    if place.startswith(LEFT_OUT):
        print(f"left out: {title} ({place})")
        continue
    if entry.get("LicenseId", entry.get("License", "")) == "":
        sys.exit(f"No licence is named for {title}")
    copyright = [line for line in listed(entry, "Copyright", "Copyright")]
    if "CopyrightFile" in entry:
        copyright.append((folder / entry["CopyrightFile"]).read_text(encoding="utf-8").strip())
    files = [folder / name for name in listed(entry, "LicenseFile", "LicenseFiles")]
    if not files:  # then the text is in the common folder, under the name of the licence
        names = re.split(r" AND | OR ", entry["LicenseId"])
        files = [source / "LICENSES" / f"{name}.txt" for name in names]
    names = []
    for file in files:
        text = file.read_text(encoding="utf-8", errors="replace").strip()
        number = texts.setdefault(text, len(texts) + 1)
        names.append(f"text {number}")
    used = " ".join(entry.get("QtUsage", "").split())
    kept.append("\n".join([
        title,
        f"  Licence: {entry.get('License', entry.get('LicenseId'))}"
        + f", see {', '.join(names)} below",
        f"  In Qt: {used}" if used else f"  In Qt: {place}",
        *("  " + line for line in "\n".join(copyright).splitlines() if line.strip()),
    ]))
    print(f"kept: {title} ({place}), {entry.get('LicenseId')}")

version = re.search(r'QT_REPO_MODULE_VERSION "([^"]+)"', (source / ".cmake.conf").read_text())[1]
rule = "=" * 78
target.write_text(
    f"Third-party parts inside the Qt {version} libraries\n\n"
    "The Qt libraries next to DeviceScope contain the parts below. The names, authors and texts are\n"
    "taken from the source code of the same version of qtbase. A few parts are used only on other\n"
    "systems; they are listed too, because it does no harm.\n\n"
    + "\n\n".join(kept)
    + "".join(f"\n\n{rule}\nText {number}\n{rule}\n\n{text}" for text, number in texts.items())
    + "\n", encoding="utf-8", newline="\n")
print(f"{len(kept)} parts, {len(texts)} texts")
