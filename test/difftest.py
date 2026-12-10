#!/usr/bin/env python3
# Copyright (c) 2026 Masahito Omote
# SPDX-License-Identifier: BSD-3-Clause
# See the file LICENSE.
"""Differential test of two helpers: the same requests to both, every
response compared.

  test/difftest.py [options] --a "HELPER [ARGS]" --b "HELPER [ARGS]"

  --seeds FIRST LAST   random sequences to try (default 1 8)
  --length N           requests per sequence (default 300)
  --before-each CMD    shell command run before each helper is started,
                       to put the engine's learning data into a known
                       state (see below)
  --pause SECONDS      wait after a helper is closed (default 1.6: long
                       enough for an engine started with --idle 1 to leave)
  --hotkeys            also send IIIMF's LE switch keys (Ctrl+Shift+Space);
                       the two helpers are known to differ on those
  --show N             print the first difference of at most N sequences

With no helper given, A is the iiimd helper and B the direct one:

  test/difftest.py --before-each 'sudo test/reset-atok-data.sh'

Both sides must start from the same learning data, or the candidate order
differs and so does everything after it.  The two helpers keep their data
in different places (see README), so a hook has to empty both, and iiimd
must not have the old data open.  test/reset-atok-data.sh is such a hook;
READ IT FIRST: it deletes your ATOK learning data.

The sequences are random keys (letters, digits, Space, Enter, BackSpace,
cursor and function keys, with and without Shift/Ctrl), on/off, reset and
focus changes, in one input context.
"""
import argparse
import random
import re
import shlex
import subprocess
import sys
import time

sys.path.insert(0, __file__.rsplit("/", 1)[0])
from helpertest import Helper  # noqa: E402

KEYS = [(32, 32), (32, 32), (10, 10), (8, 8), (27, 27), (37, 0), (39, 0), (38, 0), (40, 0),
        (118, 0), (119, 0), (120, 0), (121, 0), (117, 0), (9, 9), (36, 0), (35, 0), (127, 0),
        (28, 0), (29, 0), (25, 0), (33, 0), (34, 0), (155, 0)]


def sequence(seed, n, hotkeys):
    rnd = random.Random(seed)
    mods = [0, 0, 0, 0, 1, 2, 3] if hotkeys else [0, 0, 0, 0, 1, 2]
    out = ["on"]
    for _ in range(n):
        r = rnd.random()
        if r < 0.03:
            out.append("reset")
        elif r < 0.05:
            out.append(rnd.choice(["focus", "unfocus"]))
        elif r < 0.07:
            out += ["off", "on"]
        elif r < 0.40:
            k = rnd.choice(KEYS)
            out.append("key %d %d %d" % (k[0], k[1], rnd.choice(mods)))
        elif r < 0.50:
            ch = rnd.choice("1234567890-,./;[]@:")
            out.append("key %d %d 0" % (ord(ch), ord(ch)))
        else:
            ch = rnd.choice("aiueokstnhmyrwgzdbpjfaiueo")
            out.append("key %d %d %d" % (ord(ch.upper()), ord(ch), rnd.choice([0, 0, 0, 0, 0, 1])))
    return out


def play(argv, reqs, before, pause):
    if before:
        subprocess.run(before, shell=True, check=True, stdout=subprocess.DEVNULL)
    h = Helper(argv)
    h.ask("hello")
    cid, first = h.new()
    res = [re.sub(r"^\(\(id \. \d+\) ", "((", first)]
    for r in reqs:
        verb, _, rest = r.partition(" ")
        res.append(h.ask("%s %d%s" % (verb, cid, " " + rest if rest else "")))
    h.ask("free %d" % cid)
    h.close()
    time.sleep(pause)
    return res


def main():
    ap = argparse.ArgumentParser(usage=__doc__)
    ap.add_argument("--a", default="/usr/local/libexec/uim-atok-helper-iiimd")
    ap.add_argument("--b", default="/usr/local/libexec/uim-atok-helper-direct --idle 1")
    ap.add_argument("--seeds", nargs=2, type=int, default=[1, 8])
    ap.add_argument("--length", type=int, default=300)
    ap.add_argument("--before-each", default="")
    ap.add_argument("--pause", type=float, default=1.6)
    ap.add_argument("--hotkeys", action="store_true")
    ap.add_argument("--show", type=int, default=6)
    o = ap.parse_args()
    a, b = shlex.split(o.a), shlex.split(o.b)

    total = diffs = shown = bad = 0
    for seed in range(o.seeds[0], o.seeds[1] + 1):
        reqs = sequence(seed, o.length, o.hotkeys)
        ra = play(a, reqs, o.before_each, o.pause)
        rb = play(b, reqs, o.before_each, o.pause)
        d = [(i, x, y) for i, (x, y) in enumerate(zip(ra, rb)) if x != y]
        total += len(ra)
        diffs += len(d)
        bad += sum(1 for x in ra + rb if "(error" in x)
        if d and shown < o.show:
            i, x, y = d[0]
            shown += 1
            print("seed %d: %d of %d responses differ; first at #%d after %r"
                  % (seed, len(d), len(ra), i, (["new"] + reqs)[max(0, i - 3):i + 1]))
            print("   A:", x[:230])
            print("   B:", y[:230])
    print("seeds %d..%d: %d responses compared, %d differ; %d error responses"
          % (o.seeds[0], o.seeds[1], total, diffs, bad))
    return 1 if diffs or bad else 0


if __name__ == "__main__":
    sys.exit(main())
