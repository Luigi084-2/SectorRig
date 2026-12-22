# SPDX-License-Identifier: GPL-3.0-or-later
"""The download links of README.md and the first section of CHANGELOG.md name the version of CMakeLists.txt."""
import pathlib
import re
import sys

root = pathlib.Path(__file__).resolve().parent.parent
label = re.search(r'SECTORRIG_VERSION_LABEL "([^"]+)"', (root / "CMakeLists.txt").read_text(encoding="utf-8")).group(1)
readme = (root / "README.md").read_text(encoding="utf-8")
links = re.findall(r"/latest/download/(\S+?)\)", readme)
wrong = [l for l in links if label.replace(" ", "-") + "-" not in l and label.replace(" ", "-") + "." not in l]
section = re.search(r"^## (.+?) \u2014", (root / "CHANGELOG.md").read_text(encoding="utf-8"), re.M).group(1)
if len(links) < 6 or wrong or section != label:
    sys.exit(f"{label}: {len(links)} links, wrong: {wrong}, first section of the changelog: {section}")
print(f"{label}: {len(links)} links")
