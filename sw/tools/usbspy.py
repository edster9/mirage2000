#!/usr/bin/env python3
"""Mirage 2000: reads the USB recorder's print-out (boards/tang_console/usb_spy.v) from a serial log.
   usbspy.py LOG [-r]     the last whole print-out in it; -r: the lines' levels too"""
import re, sys
log = open(sys.argv[1], errors="replace").read()
parts = [p for p in re.findall(r"FEED[0-9A-F]{4} (?:[0-9A-F]{8}\s+){769}", log)]
if not parts: sys.exit("no whole print-out in the log yet")
w = [int(x, 16) for x in parts[-1].split()]
M = "GONE RESET SETTLE ASK SETUP DATA READ STATUS NEXT POLL POLLED REPORT NOTHING WAITF 14 15".split()
S = "device address config set-config mouse-boot mouse-idle kbd-boot kbd-idle".split()
P = {1: "OUT", 9: "IN", 5: "SOF", 13: "SETUP", 3: "DATA0", 11: "DATA1", 2: "ACK", 10: "NAK", 14: "STALL"}
R = "OK NAK STALL ERROR".split()
print(f"now: {M[w[0] >> 8 & 15]}, request {S[w[0] >> 12 & 7]}, tries {w[0] & 255};  "
      f"D+ high {(w[1] >> 24) / 2.56:.0f}%, D- high {(w[1] >> 16 & 255) / 2.56:.0f}%;  {w[1] & 1023} events")
data = []
def flush():
    if data: print("      bytes:", " ".join(f"{b:02X}" for b in data)); data.clear()
for e in w[2:2 + min(w[1] & 1023, 512)]:
    k = e >> 28
    if k == 3: data.append(e & 255); continue
    flush()
    if k == 1: print(f"{M[e >> 24 & 15]:8} request {S[e >> 20 & 7]}, mouse {e >> 16 & 1}, keyboard {e >> 17 & 1}, tries {e & 255}")
    elif k == 2:
        ans = f"{P.get(e >> 4 & 15, '?')} ({e >> 4 & 255:02X}), {e & 15}+ bytes, {'whole' if e >> 14 & 1 else 'DAMAGED'}" if e >> 15 & 1 else "no answer"
        print(f"   {S[e >> 20 & 7]:10} {P.get(e >> 16 & 15, '?'):5} -> {R[e >> 12 & 3]:5}  {ans}")
flush()
if "-r" in sys.argv:
    s = [(v >> (30 - 2 * i)) & 3 for v in w[514:770] for i in range(16)]
    t = "".join("_KJ#"[v] for v in s)               # _ both low, K: D- high, J: D+ high, # both
    for i in range(0, len(t), 128): print(f"{i / 48:6.2f} us {t[i:i + 128]}")
