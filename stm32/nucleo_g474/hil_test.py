#!/usr/bin/env python3
"""Hardware test of the safety controller from a PC, no Pi needed.
Flash with `make LINK_VCP=1 flash`, then: python3 hil_test.py /dev/cu.usbmodemXXXX
Plays the guardian over the ST-LINK USB serial and asserts the STM32's state changes."""
import os, sys, termios, time

def crc8(s):
    c = 0
    for b in s.encode():
        c ^= b
        for _ in range(8):
            c = ((c << 1) ^ 0x07) & 0xFF if c & 0x80 else (c << 1) & 0xFF
    return c

def seal(p):
    return f"{p}*{crc8(p):02X}\n".encode()

fd = os.open(sys.argv[1], os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
a = termios.tcgetattr(fd)
a[0] = 0; a[1] = 0; a[3] = 0
a[2] = termios.CS8 | termios.CREAD | termios.CLOCAL
a[4] = a[5] = termios.B115200
termios.tcsetattr(fd, termios.TCSANOW, a)
termios.tcflush(fd, termios.TCIOFLUSH)
buf = b""
seq = 0

def run(seconds, risk=None, period=0.05):
    """Send heartbeats (unless risk is None) for `seconds`; return valid lines received."""
    global buf, seq
    got, end = [], time.time() + seconds
    while time.time() < end:
        if risk is not None:
            seq += 1
            os.write(fd, seal(f"HB,{seq},2,{risk},0"))
        time.sleep(period)
        try:
            buf += os.read(fd, 256)
        except BlockingIOError:
            pass
        while b"\n" in buf:
            ln, buf = buf.split(b"\n", 1)
            ln = ln.decode(errors="replace").strip()
            if "*" in ln and f"{crc8(ln.split('*')[0]):02X}" == ln.split("*")[1]:
                got.append(ln.split("*")[0])
            else:
                got.append("BADCRC:" + ln)
    return got

def step(name, got, want):
    ok = want in got and not any(g.startswith("BADCRC") for g in got)
    print(f"{'PASS' if ok else 'FAIL'}  {name}: got {got}")
    return ok

results = []
run(0.3)  # drain anything from boot
results.append(step("first heartbeats -> NORMAL", run(1.0, risk=10), "OK"))
got = run(0.6)
results.append(step("heartbeat stops -> SAFE within 0.6 s", got, "SAFE"))
results.append(step("10 good heartbeats -> recover", run(1.0, risk=10), "OK"))
results.append(step("risk 99% for >1 s -> SAFE", run(1.6, risk=99), "SAFE"))
results.append(step("normal risk again -> recover", run(1.0, risk=10), "OK"))
# timing: how long from the last heartbeat to the SAFE line
run(0.5, risk=10)
t_last = time.time(); got = []
while "SAFE" not in got and time.time() - t_last < 1:
    got += run(0.005)
lat = (time.time() - t_last) * 1000
print(f"{'PASS' if 'SAFE' in got and lat < 300 else 'FAIL'}  detection latency {lat:.0f} ms (timeout 200 ms)")
results.append("SAFE" in got and lat < 300)
print("ALL PASS" if all(results) else "SOME FAILED")
sys.exit(0 if all(results) else 1)
