"""Checks built wheels before release: bundled libraries and license files.

Usage: python tools/check-wheels.py wheelhouse/*.whl

Each wheel may bundle libusb and nothing else (anything more would need its own license
review and source), and must carry the license texts THIRD_PARTY_NOTICES.md refers to.
"""

from __future__ import annotations

import re
import sys
import zipfile
from pathlib import PurePosixPath

ALLOWED_LIBRARIES = re.compile(r"libusb-1-[0-9a-f]+\.0\.so(\.\d+)*")
REQUIRED_LICENSE_FILES = (
    "LICENSE",
    "THIRD_PARTY_NOTICES.md",
    "LICENSES/LGPL-2.1-or-later.txt",
    "LICENSES/nanobind-BSD-3-Clause.txt",
    "LICENSES/robin-map-MIT.txt",
    "LICENSES/scan135-MIT.txt",
)


def problems(wheel: str) -> list[str]:
    """Returns what is wrong with one wheel, or nothing."""
    with zipfile.ZipFile(wheel) as archive:
        paths = [PurePosixPath(n) for n in archive.namelist() if not n.endswith("/")]
    bundled: list[str] = []
    licenses: set[str] = set()
    for path in paths:
        if path.parts[0] == "scan135.libs":
            bundled.append(path.name)
        elif path.parts[0].endswith(".dist-info") and path.parts[1:2] == ("licenses",):
            licenses.add(str(PurePosixPath(*path.parts[2:])))
    found = [f"bundles {lib}" for lib in bundled if not ALLOWED_LIBRARIES.fullmatch(lib)]
    if not any(ALLOWED_LIBRARIES.fullmatch(lib) for lib in bundled):
        found.append("does not bundle libusb")
    found += [f"lacks {f}" for f in REQUIRED_LICENSE_FILES if f not in licenses]
    return found


def main(wheels: list[str]) -> int:
    """Checks every wheel; returns the exit status."""
    if not wheels:
        print("no wheels given")
        return 1
    failed = False
    for wheel in wheels:
        found = problems(wheel)
        print(f"{'FAIL' if found else 'ok  '} {PurePosixPath(wheel).name}")
        for problem in found:
            print(f"     {problem}")
        failed = failed or bool(found)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
