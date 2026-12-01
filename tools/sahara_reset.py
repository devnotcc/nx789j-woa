#!/usr/bin/env python3
"""Kick the NX789J out of Qualcomm crash-dump (Sahara memory-debug) mode, ZTE USB 19D2:0112 (QUSB_BULK),
by sending a Sahara RESET. Runs in WSL as root after `usbipd attach --wsl --hardware-id 19D2:0112`.
  wsl -u root -e env PYTHONPATH=/home/dev/.local/lib/python3.X/site-packages python3 sahara_reset.py
Sahara: device sends HELLO(0x01); host answers HELLO_RESP(0x02) with mode; in dump mode the device then sends
MEMORY_DEBUG(0x09)/MEMORY_DEBUG_64(0x10). RESET = 0x07 (len 8) -> device replies RESET_RESP 0x08 and reboots.
Fallback: HELLO_RESP with mode 3 (command) then RESET, then a bare RESET."""
import struct, sys, time
import usb.core, usb.util

def find(timeout=60):
    t = time.time()
    while time.time() - t < timeout:
        d = usb.core.find(idVendor=0x19D2, idProduct=0x0112) or usb.core.find(idVendor=0x05C6, idProduct=0x900E)
        if d: return d
        time.sleep(0.5)
    sys.exit("no dump-mode device in WSL")

d = find()
print(f"found {d.idVendor:04x}:{d.idProduct:04x}")
try:
    if d.is_kernel_driver_active(0): d.detach_kernel_driver(0)
except Exception: pass
try: d.get_active_configuration()
except usb.core.USBError: d.set_configuration()
intf = d.get_active_configuration()[(0, 0)]
ep_in = usb.util.find_descriptor(intf, custom_match=lambda e: usb.util.endpoint_direction(e.bEndpointAddress) == usb.util.ENDPOINT_IN and usb.util.endpoint_type(e.bmAttributes) == usb.util.ENDPOINT_TYPE_BULK)
ep_out = usb.util.find_descriptor(intf, custom_match=lambda e: usb.util.endpoint_direction(e.bEndpointAddress) == usb.util.ENDPOINT_OUT and usb.util.endpoint_type(e.bmAttributes) == usb.util.ENDPOINT_TYPE_BULK)
print("eps", hex(ep_in.bEndpointAddress), hex(ep_out.bEndpointAddress))

def rd(t=2000):
    try:
        b = bytes(ep_in.read(4096, t)); cmd, ln = struct.unpack_from("<II", b) if len(b) >= 8 else (None, None)
        print(f"<- cmd {cmd:#x} len {ln} {b[:48].hex()}"); return cmd, b
    except usb.core.USBTimeoutError:
        print("<- (timeout)"); return None, b""

def wr(b): ep_out.write(b, 2000); print(f"-> {b[:16].hex()}")

RESET = struct.pack("<II", 0x07, 8)
cmd, hello = rd(5000)
if cmd == 0x01:
    ver, compat, maxlen, mode = struct.unpack_from("<IIII", hello, 8)
    print(f"HELLO ver {ver} compat {compat} mode {mode}")
    wr(struct.pack("<IIIIII", 0x02, 48, 2, 1, 0, mode) + b"\0" * 24)   # accept the device's mode (2 = memory debug)
    cmd, _ = rd(3000)
wr(RESET)
cmd, _ = rd(3000)
if cmd != 0x08:
    print("no RESET_RESP; retrying with command-mode switch")
    wr(struct.pack("<II", 0x0C, 12) + struct.pack("<I", 0))   # SWITCH_MODE (0x0C) -> image transfer pending
    rd(1500); wr(RESET); cmd, _ = rd(3000)
print("RESET_RESP ok - device should reboot" if cmd == 0x08 else "reset sent (no ack)")
