"""Convert an Ondevice 800x480 LCD framebuffer dump to PNG."""

import argparse
from pathlib import Path
import struct
import zlib


WIDTH = 800
HEIGHT = 480


def png_chunk(kind, payload):
    chunk = kind + payload
    return struct.pack(">I", len(payload)) + chunk + struct.pack(">I", zlib.crc32(chunk))


def framebuffer_to_png(raw):
    expected_bytes = WIDTH * HEIGHT * 2
    if len(raw) != expected_bytes:
        raise ValueError(f"Expected {expected_bytes} bytes, got {len(raw)}.")

    row_size = 1 + WIDTH * 3
    scanlines = bytearray(row_size * HEIGHT)
    for index, (pixel,) in enumerate(struct.iter_unpack("<H", raw)):
        row, column = divmod(index, WIDTH)
        offset = row * row_size + 1 + column * 3
        red = pixel >> 11
        green = (pixel >> 5) & 0x3F
        blue = pixel & 0x1F
        scanlines[offset] = (red << 3) | (red >> 2)
        scanlines[offset + 1] = (green << 2) | (green >> 4)
        scanlines[offset + 2] = (blue << 3) | (blue >> 2)

    header = struct.pack(">IIBBBBB", WIDTH, HEIGHT, 8, 2, 0, 0, 0)
    return (
        b"\x89PNG\r\n\x1a\n"
        + png_chunk(b"IHDR", header)
        + png_chunk(b"IDAT", zlib.compress(scanlines))
        + png_chunk(b"IEND", b"")
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dump", type=Path, help="RGB565 binary captured from the LCD buffer")
    parser.add_argument("output", type=Path, help="destination PNG")
    args = parser.parse_args()

    try:
        if args.dump.resolve() == args.output.resolve():
            raise ValueError("Use distinct input and output files.")
        args.output.write_bytes(framebuffer_to_png(args.dump.read_bytes()))
    except (OSError, ValueError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
