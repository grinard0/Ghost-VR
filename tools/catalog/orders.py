# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
"""The Library's orders, worked out here so the console never sorts by name.

Each order is a string holding every version's index in the app's VERSIONS (a game, then its `v`), three base-90
characters each: 17,604 versions take 53 KB, decoded once when an order is first used (src/catalog/order.js)."""
import re
import unicodedata

DIGITS = "".join(chr(c) for c in range(35, 126) if chr(c) != "\\")   # '#'..'}' without the backslash: 90, none escaped in JSON
UEVR_RANK = {"well": 0, "ok": 1, "poor": 2}


def name_key(name):
    """A to Z by the first letter or digit, capitals and accents aside: '!N1GHT' is under N, 'rFactor 2' under R."""
    plain = "".join(c for c in unicodedata.normalize("NFKD", name) if not unicodedata.combining(c)).casefold()
    return re.sub(r"^[^a-z0-9]+", "", plain) or "\uffff" + plain, name


def day_of(game):
    """The day a game came out, as steam_facts.py counts them; the middle of its year when only that is known."""
    return game.get("d") or (int((game["y"] - 2010) * 365.25) + 182 if game.get("y") else -9999)


def packed(order):
    n = len(DIGITS)
    return "".join(DIGITS[i // (n * n)] + DIGITS[i // n % n] + DIGITS[i % n] for i in order)


def orders(games):
    versions = [version for game in games for version in [game, *game.get("v", [])]]
    assert len(versions) < len(DIGITS) ** 3
    by_name = sorted(range(len(versions)), key=lambda i: (name_key(versions[i]["n"]), i))
    place = {index: at for at, index in enumerate(by_name)}
    popular = sorted(by_name, key=lambda i: (-versions[i].get("p", 0), UEVR_RANK.get(versions[i].get("q"), 3), place[i]))
    newest = sorted(by_name, key=lambda i: -day_of(versions[i]))
    return {"popular": packed(popular), "name": packed(by_name), "newest": packed(newest)}
