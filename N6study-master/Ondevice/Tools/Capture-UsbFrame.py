"""Request one 800x480 RGB565 frame from the Ondevice USB CDC port."""

import argparse
from pathlib import Path
import re
import runpy
import struct


HEADER = struct.Struct("<4sHHII")
WIDTH = 800
HEIGHT = 480


def read_frame(port):
    port.write(b"CAPTURE\n")
    data = port.read(HEADER.size)
    if len(data) != HEADER.size:
        raise ValueError("Timed out waiting for a capture response.")

    magic, width, height, size, sequence = HEADER.unpack(data)
    if magic != b"ODF1" or (width, height) != (WIDTH, HEIGHT):
        raise ValueError("Invalid capture header. Check that this is the CN18 COM port.")
    if not size:
        raise ValueError("The camera did not produce a snapshot.")
    if size != width * height * 2:
        raise ValueError(f"Unexpected RGB565 payload size: {size}.")

    frame = port.read(size)
    if len(frame) != size:
        raise ValueError(f"Incomplete capture: received {len(frame)} of {size} bytes.")
    return sequence, frame


def save_numbered_png(output, image):
    if not output.suffix:
        output = output.with_suffix(".png")

    pattern = re.compile(
        rf"{re.escape(output.stem)}\(([0-9]+)\){re.escape(output.suffix)}",
        re.IGNORECASE,
    )
    numbers = (
        int(match[1])
        for entry in output.parent.iterdir()
        if (match := pattern.fullmatch(entry.name))
    )
    number = max(numbers, default=-1) + 1
    while True:
        path = output.with_name(f"{output.stem}({number}){output.suffix}")
        try:
            file = path.open("xb")
        except FileExistsError:
            number += 1
            continue

        try:
            with file:
                file.write(image)
        except OSError:
            path.unlink(missing_ok=True)
            raise
        return path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port", help="CN18 CDC port, for example COM12")
    parser.add_argument("output", type=Path, help="base PNG filename (a sequence number is appended)")
    args = parser.parse_args()
    try:
        import serial
    except ImportError:
        parser.exit(1, "Install pyserial with: python -m pip install pyserial\n")

    converter = Path(__file__).with_name("Convert-LcdFrame.py")
    to_png = runpy.run_path(str(converter))["framebuffer_to_png"]
    try:
        with serial.Serial(args.port, 115200, timeout=10, write_timeout=2) as port:
            port.reset_input_buffer()
            sequence, frame = read_frame(port)
        saved_path = save_numbered_png(args.output, to_png(frame))
    except (OSError, ValueError) as error:
        parser.exit(1, f"{error}\n")
    print(f"Saved frame {sequence} to {saved_path}")


if __name__ == "__main__":
    main()
