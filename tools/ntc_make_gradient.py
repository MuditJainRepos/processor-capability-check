#!/usr/bin/env python3
"""Generate an uncompressed 32bpp TGA x/y gradient for astcenc inputs.

Usage: ntc_make_gradient.py <out.tga> [width] [height]   (default 1152x648,
divisible by ASTC 4x4 and 6x6 blocks). Content is a smooth gradient so
astcenc -medium is fast; decode timing is content-independent for ASTC
fixed-function sampling, and the gradient gives a predictable centre
pixel (~127,127,128) for readback checks.
"""
import struct
import sys

def main() -> None:
    out = sys.argv[1] if len(sys.argv) > 1 else "gradient.tga"
    w = int(sys.argv[2]) if len(sys.argv) > 2 else 1152
    h = int(sys.argv[3]) if len(sys.argv) > 3 else 648
    hdr = struct.pack("<BBBHHBHHHHBB", 0, 0, 2, 0, 0, 0, 0, 0, w, h, 32, 0)
    px = bytearray()
    for y in range(h):
        g = y * 255 // (h - 1) if h > 1 else 0
        for x in range(w):
            r = x * 255 // (w - 1) if w > 1 else 0
            px += bytes((128, g, r, 255))  # B,G,R,A
    with open(out, "wb") as f:
        f.write(hdr + bytes(px))
    print(f"wrote {out} {w}x{h} ({len(hdr) + len(px)} bytes)")

if __name__ == "__main__":
    main()
