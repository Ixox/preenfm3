#!/usr/bin/env python3
"""Check the `rblock` console command on a real synth, and measure it.

Reads the firmware, a user waveform, the parameters of the 6 instruments, the screen,
some folder lists and a file block by block, and compares them with `firmware dump`,
`dump`, `ps`, `ls` and `pull`.
Do not touch the synth while it runs.

    ./scripts/rblock_test.py
    ./scripts/rblock_test.py --file 0:/pfm3/PW_LITE.BNK
    ./scripts/rblock_test.py --length 960 --port /dev/ttyACM1

Without --file, a 64 KB test file 0:/RBTEST.BIN is written, then deleted.

Requires pyserial. Close the web console page and any terminal first: only one
program can hold the port.
"""

import argparse
import os
import sys
import time
import zlib

from push_bench import BAUD, find_port, serial

TEST_FILE = "0:/RBTEST.BIN"


class Console:
    def __init__(self, path):
        self.port = serial.Serial(path, BAUD, timeout=3)
        time.sleep(0.3)
        self.port.reset_input_buffer()

    def send(self, line):
        self.port.write(line.encode("ascii") + b"\n")

    def line(self):
        """The next line that is not an E or N notification."""
        while True:
            raw = self.port.readline()
            if not raw.endswith(b"\n"):
                raise RuntimeError("timeout, received %r" % raw)
            text = raw.decode("latin-1").rstrip("\r\n")
            if not text.startswith(("E ", "N ")):
                return text

    def body(self, count):
        data = self.port.read(count)
        if len(data) != count:
            raise RuntimeError("timeout, %d bytes of %d" % (len(data), count))
        return data

    def expect(self, wanted):
        got = self.line()
        if got != wanted:
            raise RuntimeError("expected %r, received %r" % (wanted, got))

    def block(self, offset, length, target):
        """(data, total), or the ERR line."""
        self.send("rblock %d %d %s" % (offset, length, target))
        head = self.line()
        if head.startswith("ERR"):
            return head
        tag, start, count, total, crc = head.split(" ")
        count, total = int(count), int(total)
        if tag != "B" or int(start) != offset or count != max(0, min(length, total - offset)):
            raise RuntimeError("bad header %r" % head)
        data = self.body(count)
        self.expect("OK")
        if "%08X" % zlib.crc32(data) != crc:
            raise RuntimeError("bad CRC at %d" % offset)
        return data, total

    def read_all(self, target, length):
        data = bytearray()
        slowest = blocks = 0
        start = time.time()
        while True:
            before = time.time()
            reply = self.block(len(data), length, target)
            if isinstance(reply, str):
                raise RuntimeError(reply)
            slowest = max(slowest, time.time() - before)
            blocks += 1
            data += reply[0]
            if len(data) >= reply[1]:
                break
        spent = time.time() - start
        print("  rblock: %d bytes in %.1f s, %.0f KB/s, %.2f ms per block, slowest %.0f ms"
              % (len(data), spent, len(data) / 1024 / spent, spent * 1000 / blocks, slowest * 1000))
        return bytes(data)

    def pull(self, path):
        start = time.time()
        self.send("pull " + path)
        head = self.line()
        if not head.startswith("PULL "):
            raise RuntimeError(head)
        data = self.body(int(head.split()[1]))
        self.expect("OK")
        spent = time.time() - start
        print("  pull:   %d bytes in %.1f s, %.0f KB/s" % (len(data), spent, len(data) / 1024 / spent))
        return data

    def push(self, path, data):
        self.send("push %s %d" % (path, len(data)))
        self.expect("PUSH %d" % len(data))
        self.port.write(data)
        self.expect("OK")

    def firmware(self):
        self.send("firmware dump")
        data = self.body(int(self.line().split()[1]))
        self.expect("C %08X" % zlib.crc32(data))
        self.expect("OK")
        return data

    def table(self, number):
        self.send("dump %d" % number)
        data = self.body(4 + 4 * int(self.line().split()[2]))
        self.expect("OK")
        return data


    def params(self, timbre):
        self.send("dump %d" % timbre)
        data = self.body(4 * int(self.line().split()[2]))
        self.expect("OK")
        return data

    def ls(self, folder):
        """The text of `ls` without the OK, or the ERR line."""
        self.send("ls " + folder)
        text = ""
        while True:
            line = self.line()
            if line.startswith("ERR"):
                return line
            if line == "OK":
                return text.encode("latin-1")
            text += line + "\n"

    def shot(self):
        self.send("ps")
        data = self.body(int(self.line().split()[4]))
        self.expect("OK")
        return data


def main():
    ap = argparse.ArgumentParser(description="preenfm3 rblock test")
    ap.add_argument("--port", help="serial port (default: the preenfm3 console)")
    ap.add_argument("--file", help="file of the card to read (default: a new test file)")
    ap.add_argument("--length", type=int, default=448, help="bytes per block (default 448)")
    args = ap.parse_args()

    path = args.port or find_port()
    if path is None:
        sys.exit("no preenfm3 console found")
    console = Console(path)
    failed = []

    def check(name, good):
        print("%s %s" % ("ok    " if good else "FAILED", name))
        if not good:
            failed.append(name)

    if isinstance(console.block(0, 1, "firmware"), str):
        sys.exit("this firmware has no rblock command")

    firmware = console.firmware()
    check("firmware", console.read_all("firmware", args.length) == firmware)

    console.send("dump 21")
    if console.line().startswith("ERR"):
        print("skipped user waveform: no PFM3 in this firmware")
    else:
        console.port.timeout = 0.3
        while console.port.read(4096):
            pass
        console.port.timeout = 3
        check("user waveform", console.read_all("dump 21", args.length) == console.table(21))

    for timbre in range(1, 7):
        check("dump %d" % timbre, console.read_all("dump %d" % timbre, args.length) == console.params(timbre))

    for folder in ("0:/", "0:/pfm3", "0:/samples"):
        listed = console.ls(folder)
        if isinstance(listed, str):
            check("ls %s: same error" % folder, console.block(0, 448, "ls " + folder) == listed)
        else:
            check("ls %s, %d lines" % (folder, listed.count(b"\n")), console.read_all("ls " + folder, args.length) == listed)

    # The CPU bar and the meters move between two screenshots: compare most of it.
    block_shot, shot = console.read_all("shot", args.length), console.shot()
    same = sum(a == b for a, b in zip(block_shot, shot)) * 100 / len(shot)
    check("screenshot, %.1f %% as ps" % same, len(block_shot) == len(shot) and same > 95)

    # The reply sizes around the multiples of a USB packet (32 bytes).
    slowest = 0
    good = True
    for length in list(range(1, 130)) + list(range(890, 961)):
        before = time.time()
        good = good and console.block(0, length, "firmware")[0] == firmware[:length]
        slowest = max(slowest, time.time() - before)
    check("all sizes, slowest %.0f ms" % (slowest * 1000), good and slowest < 0.5)

    size = len(firmware)
    check("same block twice", console.block(5000, 448, "firmware") == console.block(5000, 448, "firmware"))
    check("end of the target", console.block(size, 448, "firmware") == (b"", size))
    check("length 0", console.block(0, 0, "firmware") == "ERR args")
    check("length 961", console.block(0, 961, "firmware") == "ERR args")
    check("unknown target", console.block(0, 10, "foo") == "ERR args")
    check("missing file", str(console.block(0, 10, "0:/NOFILE.XYZ")).startswith("ERR open fr="))

    target = args.file or TEST_FILE
    if not args.file:
        console.send("ls 0:/")
        names = []
        while not names or not names[-1].startswith(("OK", "ERR")):
            names.append(console.line())
        if any(name.startswith("f RBTEST.BIN ") for name in names):
            sys.exit("0:/RBTEST.BIN is already on the card: delete it, or use --file")
        # Half of it is 0xFF, as in a quiet sample.
        console.push(TEST_FILE, os.urandom(32768) + b"\xff" * 32768)
    try:
        check("file " + target, console.read_all(target, args.length) == console.pull(target))
        if not args.file:
            new = b"changed"
            console.block(0, 448, target)
            console.push(target, new)
            check("file changed between two blocks", console.block(0, 448, target) == (new, len(new)))
    finally:
        if not args.file:
            console.send("del " + TEST_FILE)
            console.expect("OK")
    print("%d FAILED" % len(failed) if failed else "all ok")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
