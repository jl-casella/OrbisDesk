#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise managed import copying, duplicate destinations and interrupted-copy recovery on host filesystems."""
import pathlib
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix="orbisdesk-import-copy-") as temp:
    work = pathlib.Path(temp)
    binary = work / "test-import-copy"
    subprocess.run([
        "c++", "-std=c++17", "-DSTEAM_HOST=1", "-g", "-O1", "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
        "-no-pie", "-Wall", "-Wextra", "-Werror", "-I" + str(root / "native/steam"),
        str(root / "tests/steam_import_copy_host.cpp"), str(root / "native/steam/steam_import_copy.cpp"),
        "-o", str(binary),
    ], check=True)
    subprocess.run([str(binary), str(work / "sandbox")], check=True, timeout=120)
