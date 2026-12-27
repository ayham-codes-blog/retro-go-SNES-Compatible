#!/usr/bin/env python3
"""Benchmark and profile the Retro-Go SNES core over UART0 (start a SNES game first).

Run it with the ESP-IDF Python (has pyserial), e.g.
  uart_ctl.py -p /dev/ttyUSB0 cmd "bench 300"
  uart_ctl.py -p /dev/ttyUSB0 cmd "benchcrc 300"
  uart_ctl.py -p /dev/ttyUSB0 prof 5 --elf retro-core/build/retro-core.elf
  uart_ctl.py -p /dev/ttyUSB0 cmd "split"            render split statistics
  uart_ctl.py -p /dev/ttyUSB0 cmd "save /sd/x.st"    also: load, heap
  uart_ctl.py -p /dev/ttyUSB0 log 5                  print the output for 5 s
Adapted from fcipaq/snes9x_esp32.
"""
import argparse, struct, time, zlib
import serial

try:
    import termios
except ImportError:  # Windows
    termios = None


class Board:
    def __init__(self, port, echo=False):
        # open with DTR and RTS released so the board is not reset
        self.ser = serial.Serial(baudrate=115200, timeout=0.1)
        self.ser.port = port
        self.ser.dtr = False
        self.ser.rts = False
        self.ser.open()
        if termios:
            attr = termios.tcgetattr(self.ser.fd)
            attr[2] &= ~termios.HUPCL  # no reset when the port is closed
            termios.tcsetattr(self.ser.fd, termios.TCSANOW, attr)
        self.echo, self.buf, self.lines = echo, b"", []

    def reset(self):
        self.ser.dtr = False
        self.ser.rts = True
        time.sleep(0.1)
        self.ser.reset_input_buffer()
        self.ser.rts = False
        self.ser.dtr = False

    def line(self, timeout):
        end = time.time() + timeout
        while b"\n" not in self.buf:
            if time.time() > end:
                return None
            self.buf += self.ser.read(max(1, self.ser.in_waiting))
        raw, self.buf = self.buf.split(b"\n", 1)
        text = raw.decode("utf-8", "replace").rstrip("\r")
        self.lines.append(text)
        if self.echo:
            print(text, flush=True)
        return text

    def log(self, seconds):
        end, out = time.time() + seconds, []
        while time.time() < end:
            text = self.line(max(0.05, end - time.time()))
            if text is not None:
                out.append(text)
        return out

    def expect(self, *prefixes, timeout=5):
        end = time.time() + timeout
        while time.time() < end:
            text = self.line(max(0.05, end - time.time()))
            if text is None:
                continue
            for p in prefixes:
                if text.startswith(p):
                    return text
            if text.startswith("#ERR"):
                raise RuntimeError(text)
        raise TimeoutError(f"no {prefixes}")

    def cmd(self, command, timeout=10):
        self.ser.write(f":{command}\n".encode())
        start = len(self.lines)
        self.expect("#OK", timeout=timeout)
        return [l for l in self.lines[start:] if l.startswith("#")]

    def _data(self, timeout):
        _, size, crc = self.expect("#DATA", timeout=timeout).split()
        size = int(size)
        end = time.time() + 10 + size / 5000
        while len(self.buf) < size and time.time() < end:
            self.buf += self.ser.read(max(1, self.ser.in_waiting))
        data, self.buf = self.buf[:size], self.buf[size:]
        if zlib.crc32(data) != int(crc, 16):
            raise RuntimeError("data CRC mismatch")
        return data

    def fast(self, on=True):
        """Faster console for big transfers; switch back afterwards."""
        rate = 2000000 if on else 115200
        self.cmd(f"baud {rate}")
        self.ser.baudrate = rate
        time.sleep(0.05)

    def profile(self, seconds):
        """Returns the sampled program counters of core 0 and core 1."""
        self.cmd("prof start")
        time.sleep(seconds)
        self.fast()
        try:
            self.ser.write(b":prof stop\n")
            cores = [self._data(10) for _ in range(2)]
            self.expect("#OK")
        finally:
            self.fast(False)
        return [struct.unpack(f"<{len(c) // 4}I", c) for c in cores]


def profile_report(cores, elf, top=40):
    import bisect, collections, subprocess
    syms = []
    for l in subprocess.check_output(["xtensa-esp32s3-elf-nm", "-n", elf], text=True).splitlines():
        p = l.split()
        if len(p) == 3 and p[1] in "tTwW":
            syms.append((int(p[0], 16), p[2]))
    addrs = [s[0] for s in syms]
    for n, c in enumerate(cores):
        print(f"--- core {n}: {len(c)} samples")
        hist = collections.Counter()
        for pc in c:
            i = bisect.bisect_right(addrs, pc) - 1
            where = "flash" if pc >> 24 == 0x42 else "ram"
            hist[(syms[i][1] if i >= 0 and pc - addrs[i] < 65536 else hex(pc), where)] += 1
        for (name, where), k in hist.most_common(top):
            print(f"{100 * k / max(1, len(c)):6.2f}% {where:5} {name}")


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("-p", "--port", default="/dev/ttyUSB0")
    ap.add_argument("--reset", action="store_true")
    ap.add_argument("--elf", default="retro-core/build/retro-core.elf")
    ap.add_argument("--top", type=int, default=40)
    ap.add_argument("action", choices=["log", "prof", "cmd"])
    ap.add_argument("arg")
    a = ap.parse_args()
    b = Board(a.port, echo=a.action == "log")
    if a.reset:
        b.reset()
        if a.action != "log":
            b.log(4)
    if a.action == "log":
        b.log(float(a.arg))
    elif a.action == "prof":
        profile_report(b.profile(float(a.arg)), a.elf, a.top)
    else:
        print("\n".join(b.cmd(a.arg, timeout=180)))
