# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) RaringM
"""Translator inventory, per-language coverage and review of changed wording."""

from __future__ import annotations

import json
import re
from collections import defaultdict
from dataclasses import asdict, dataclass, replace

SLOT = re.compile(r"\{[0-9]\}")
COUNT_CONTEXTS = ("@one", "@other")


@dataclass(frozen=True)
class Use:
    """One place where a display writer consumes a key."""

    site: str
    field: str
    limit: int | None
    page: str = ""
    row: str = ""
    source: str = ""
    arguments: tuple[tuple[str, int | None], ...] = ()
    word_choices: tuple[str, ...] = ()  # Translated alternatives for {0}.
    suffix: tuple[str, int] | tuple[()] = ()  # Translated key and remaining literal bytes.

    def sort_key(self) -> tuple:
        args = tuple((name, bound if bound is not None else -1) for name, bound in self.arguments)
        limit = self.limit if self.limit is not None else -1
        return self.site, self.field, limit, self.page, self.row, self.source, args, self.word_choices, self.suffix


@dataclass(frozen=True, order=True)
class Entry:
    english: str
    context: str = ""

    @property
    def key(self) -> str:
        return f"{self.context}\x04{self.english}" if self.context else self.english


@dataclass(frozen=True)
class Coverage:
    total: int
    translated: int
    same: int
    missing: tuple[Entry, ...]
    overflows: tuple[str, ...]
    unchecked: tuple[str, ...]


def entries(uses: list[tuple[Entry, Use]]) -> dict[Entry, tuple[Use, ...]]:
    grouped: dict[Entry, set[Use]] = defaultdict(set)
    for entry, use in uses:
        grouped[entry].add(use)
    return {entry: tuple(sorted(grouped[entry], key=Use.sort_key)) for entry in sorted(grouped)}


def rendered_bytes(text: str, use: Use, table: dict[str, str]) -> int:
    slots = SLOT.findall(text)
    size = len(text.encode())
    if use.suffix:
        key, fixed = use.suffix
        size += len(table.get(key, key).encode()) + fixed
    for slot in slots:
        index = int(slot[1])
        bound = use.arguments[index][1] if index < len(use.arguments) else None
        if index == 0 and use.word_choices:
            bound = max(len(table.get(key, key).encode()) for key in use.word_choices)
        if bound is None:
            raise ValueError(f"{use.site}: unknown substitution limit for {slot} in {text!r}")
        size += bound - len(slot)
    return size


def coverage(inventory: dict[Entry, tuple[Use, ...]], table: dict[str, str]) -> Coverage:
    missing, overflows, unchecked = [], [], []
    translated = same = 0
    for entry, uses in sorted(inventory.items()):
        value = table.get(entry.key)
        if value is None and entry.context in COUNT_CONTEXTS:
            value = table.get(entry.english)
        if value is None:
            missing.append(entry)
            continue
        if value == entry.english:
            same += 1
        else:
            translated += 1
        for use in uses:
            if use.limit is None:
                unchecked.append(f"{use.site}: unknown field limit for {entry.key!r}")
                continue
            try:
                size = rendered_bytes(value, use, table)
            except ValueError as error:
                unchecked.append(str(error))
                continue
            if size > use.limit:
                overflows.append(f"{use.site} ({use.field}): {size} UTF-8 bytes, limit {use.limit}, key {entry.key!r}")
    return Coverage(len(inventory), translated, same, tuple(missing), tuple(overflows), tuple(unchecked))


def placed(uses: tuple[Use, ...]) -> list[dict]:
    """The uses as the inventory file keeps them: the source file without its line, so moving code does not change
    the file, and once where only the line told two uses apart."""
    kept = {replace(use, source=re.sub(r":\d+$", "", use.source)) for use in uses}
    in_order = sorted(kept, key=Use.sort_key)  # `uses` are in the order of their lines
    return [{key: value for key, value in asdict(use).items() if value not in ("", ())} for use in in_order]


def render(inventory: dict[Entry, tuple[Use, ...]]) -> str:
    rows = (
        {
            "english": entry.english,
            "context": entry.context,
            "tightest_bytes": min((use.limit for use in uses if use.limit is not None), default=None),
            "uses": placed(uses),
        }
        for entry, uses in sorted(inventory.items())
    )
    return "[\n" + ",\n".join(json.dumps(row, ensure_ascii=False, separators=(",", ":")) for row in rows) + "\n]\n"


def wording_changes(old: str, new: str) -> list[tuple[str, Entry, Entry]]:
    """Match placements which still identify one key after wording edits."""

    def sites(version: str) -> dict[str, Entry]:
        found: dict[str, set[Entry]] = defaultdict(set)
        for row in json.loads(version):
            for use in row["uses"]:
                found[use["site"]].add(Entry(row["english"], row["context"]))
        return {site: found[site].pop() for site in found if len(found[site]) == 1}

    before, after = sites(old), sites(new)
    return [
        (site, before[site], after[site])
        for site in sorted(before.keys() & after.keys())
        if before[site] != after[site]
    ]
