# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) RaringM
"""The project's licence identifier and copyright holder, and the two lines every source file begins with."""

from __future__ import annotations

SPDX_ID = "GPL-3.0-or-later"
HOLDER = "RaringM"


def header(comment: str) -> list[str]:
    """The licence lines with ``comment`` as the comment marker ("//" for C, "#" for Python and make)."""
    return [f"{comment} SPDX-License-Identifier: {SPDX_ID}", f"{comment} Copyright (C) {HOLDER}"]
