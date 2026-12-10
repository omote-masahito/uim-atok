#!/usr/bin/env python3
# Copyright (c) 2026 Masahito Omote
# SPDX-License-Identifier: BSD-3-Clause
# See the file LICENSE.
"""Send malformed IIIMP to the direct engine's socket for ATOK's own windows.

  test/iiimp-fuzz.py SOCKET [SEED [N]]

SOCKET is what `uim-atok-helper-direct --start-engine' prints
($XDG_RUNTIME_DIR/uim-atok/iiimp).  N messages (default 2000) are sent:
random bodies, truncated and over-long ones, bad counts.  Requests that
would reach ATOK name an input context that does not exist, so this tries
the engine's own parser (helper-direct/iiimp.c), not ATOK.  At the end a
well-formed client must still be served; the last line shows the opcodes of
what it was sent (100, 2, 8, 21, 99 are protocol version, connect reply,
input method list, createic reply, aux getvalues reply).

Run it against an engine built with -fsanitize=address,undefined
(ASAN_OPTIONS=alloc_dealloc_mismatch=0: ATOK's own libraries trip that
check) to see more than "it did not crash".
"""
import os, random, socket, struct, sys
path, seed, N = sys.argv[1], int(sys.argv[2]) if len(sys.argv) > 2 else 1, int(sys.argv[3]) if len(sys.argv) > 3 else 2000
rnd = random.Random(seed)
def msg(op, body):
    body += b'\0' * (-len(body) % 4)
    return bytes([op]) + (len(body) // 4).to_bytes(3, 'big') + body
def s16(t): 
    b = t.encode('utf-16-le'); d = struct.pack('<H', len(b)) + b
    return d + b'\0' * (-len(d) % 4)
CONNECT = msg(1, b'l\x03' + s16('fuzz@vm:0') + b'\0\0\0\0')
def aux(op, ic, name, ints, strs):
    sv = b''.join(s16(x) for x in strs)
    return msg(op, struct.pack('<HHI', 1, ic, 0) + s16(name) + struct.pack('<I', 4 * len(ints)) + b''.join(struct.pack('<i', i) for i in ints) + struct.pack('<I', len(sv)) + sv)
def conn():
    s = socket.socket(socket.AF_UNIX); s.settimeout(2); s.connect(path); return s
def drain(s):
    try:
        s.settimeout(0.01)
        while s.recv(65536): pass
    except (socket.timeout, OSError): pass
ops = [1, 3, 6, 8, 10, 12, 15, 18, 20, 22, 24, 26, 28, 30, 32, 34, 96, 98, 91, 93, 0, 127, 50]
dropped = 0
s = conn(); s.sendall(CONNECT)
for i in range(N):
    kind = rnd.randrange(8)
    try:
        if kind == 0:   # random body, known opcode, no such ic
            m = msg(rnd.choice(ops[1:]), struct.pack('<HH', 1, 9) + os.urandom(rnd.randrange(0, 120)))
        elif kind == 1: # well-formed aux to an ic that does not exist, then bytes flipped
            m = bytearray(aux(rnd.choice([96, 98]), 9, 'jp.co.justsystem.atokx3.PropertyAux', [rnd.randrange(-2**31, 2**31) for _ in range(rnd.randrange(0, 9))], ['x' * rnd.randrange(0, 40) for _ in range(rnd.randrange(0, 6))]))
            for _ in range(rnd.randrange(0, 6)):
                k = rnd.randrange(4, len(m)); m[k] = rnd.randrange(256)
            m = bytes(m)
        elif kind == 2: # header claims more or less than is sent
            body = os.urandom(rnd.randrange(0, 64) * 4)
            m = bytes([rnd.choice(ops)]) + rnd.randrange(0, 40).to_bytes(3, 'big') + body
        elif kind == 3: # truncated in the middle
            m = aux(98, 9, 'a' * rnd.randrange(0, 300), list(range(rnd.randrange(0, 50))), ['s'] * rnd.randrange(0, 20))
            m = m[:rnd.randrange(1, len(m))]
        elif kind == 4: # huge counts
            m = msg(rnd.choice([96, 98]), struct.pack('<HHI', 1, 9, 0) + s16('n') + struct.pack('<I', rnd.choice([0xffffffff, 0x7ffffffc, 4 * 100000])) + os.urandom(16))
        elif kind == 5: # forward event with odd contents
            m = msg(12, struct.pack('<HHII', 1, 9, rnd.choice([0, 1, 2, 7]), rnd.choice([0, 15, 16, 32, 0xfffffff0])) + os.urandom(rnd.randrange(0, 48)))
        elif kind == 6: # long-form length / oversized
            m = bytes([0x80 | rnd.choice(ops)]) + os.urandom(7) if rnd.random() < .5 else bytes([98, 0xff, 0xff, 0xff])
        else:           # garbage
            m = os.urandom(rnd.randrange(1, 64))
        s.sendall(m); drain(s)
    except OSError:
        dropped += 1
        try: s.close()
        except OSError: pass
        s = conn(); s.sendall(CONNECT)
s.close()
# the server must still serve a well-behaved client
s = conn(); s.settimeout(3); s.sendall(CONNECT)
s.sendall(msg(20, struct.pack('<HH', 1, 0)))
s.sendall(aux(98, 1, 'jp.co.justsystem.atokx3.GenericAux', [7, 0, -14680064, 2, 0, 69638, 1], []))
import time; time.sleep(0.5)
data = b''
try:
    while True:
        d = s.recv(65536)
        if not d: break
        data += d
except socket.timeout: pass
seen = []
while len(data) >= 4:
    n = int.from_bytes(data[1:4], 'big') * 4; seen.append(data[0]); data = data[4 + n:]
print('fuzz: %d messages, %d reconnects; afterwards the server answered opcodes %s' % (N, dropped, seen))
