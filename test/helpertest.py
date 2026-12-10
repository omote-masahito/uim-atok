#!/usr/bin/env python3
# Copyright (c) 2026 Masahito Omote
# SPDX-License-Identifier: BSD-3-Clause
# See the file LICENSE.
"""Drive uim-atok-helper by hand, without uim.

  test/helpertest.py [--helper PATH] [helper options] -- SCRIPT...

PATH defaults to /usr/local/libexec/uim-atok-helper-direct; the iiimd
helper (uim-atok-helper-iiimd) takes the same scripts.

Each SCRIPT word is typed into one input context:
  letters, digits, symbols   keys
  Z on    z off     (conversion mode, as uim's on/off keys do)
  ' ' space   . Enter   B BackSpace   E Escape   < > Left Right   F F7
  R reset   U unfocus   I focus

Example:
  test/helpertest.py -- "Zkyouhaiitenkidesu ."
prints every response of the helper; the last line should hold
  (commit "今日はいい天気です")
"""
import subprocess
import sys

SPECIAL = {
    ' ': (32, 32), '.': (10, 10), 'B': (8, 8), 'E': (27, 27),
    '<': (37, 0), '>': (39, 0), 'F': (118, 0),
}


class Helper:
    def __init__(self, argv):
        self.p = subprocess.Popen(argv, stdin=subprocess.PIPE, stdout=subprocess.PIPE)

    def ask(self, line):
        self.p.stdin.write((line + "\n").encode())
        self.p.stdin.flush()
        return self.p.stdout.readline().decode("utf-8", "replace").rstrip("\n")

    def new(self):
        resp = self.ask("new")
        if not resp.startswith("((id . "):
            raise RuntimeError(resp)
        return int(resp[len("((id . "):].split(")")[0]), resp

    def close(self):
        self.p.stdin.close()
        self.p.wait()


def requests(script, cid):
    for ch in script:
        if ch == 'Z':
            yield "on %d" % cid
        elif ch == 'z':
            yield "off %d" % cid
        elif ch == 'R':
            yield "reset %d" % cid
        elif ch == 'U':
            yield "unfocus %d" % cid
        elif ch == 'I':
            yield "focus %d" % cid
        elif ch in SPECIAL:
            yield "key %d %d %d 0" % ((cid,) + SPECIAL[ch])
        elif ch.isalpha():
            yield "key %d %d %d %d" % (cid, ord(ch.upper()), ord(ch), 1 if ch.isupper() else 0)
        else:
            yield "key %d %d %d 0" % (cid, ord(ch), ord(ch))


def main():
    args = sys.argv[1:]
    helper = "/usr/local/libexec/uim-atok-helper-direct"
    if "--" not in args:
        sys.exit(__doc__)
    opts, scripts = args[:args.index("--")], args[args.index("--") + 1:]
    if opts[:1] == ["--helper"]:
        helper, opts = opts[1], opts[2:]
    h = Helper([helper] + opts)
    print(h.ask("hello"))
    for script in scripts:
        cid, resp = h.new()
        print("new ->", resp)
        for req in requests(script, cid):
            print(req.replace(" %d" % cid, "", 1), "->", h.ask(req))
        print("free ->", h.ask("free %d" % cid))
    h.close()


if __name__ == "__main__":
    main()
