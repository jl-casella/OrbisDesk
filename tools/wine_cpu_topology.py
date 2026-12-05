#!/usr/bin/env python3
# SPDX-License-Identifier: LGPL-2.1-or-later
"""Apply the PS4 CPU topology implementation before Wine's host-specific paths."""
from pathlib import Path

ANCHOR = "#ifdef linux\n\n/* Helper function for counting bitmap values"

def patch_cpu_topology(text):
    if text.count(ANCHOR) != 1:
        raise ValueError("Wine CPU topology platform context changed")
    body = (Path(__file__).resolve().parents[1] /
            "platform/ps4/pw_cpu_topology.inc.c").read_text()
    return text.replace(ANCHOR, "#ifdef __ORBIS__\n\n" + body +
                        "\n#elif defined(linux)\n\n/* Helper function for counting bitmap values", 1)
