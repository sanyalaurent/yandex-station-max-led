"""Inspect a full-frame GIF for the 25 by 16 LED panel. Requires Pillow."""
import argparse
import io
import statistics
import struct
from pathlib import Path

from PIL import Image


def require(condition, why):
    if not condition:
        raise ValueError(why)


def verify(path, size, ms):
    src = io.BytesIO(path.read_bytes())

    def read(n):
        block = src.read(n)
        require(len(block) == n, "unexpected EOF")
        return block

    def chunks():
        blocks = []
        while True:
            n = read(1)[0]
            if not n:
                return blocks
            blocks.append(read(n))

    def palette(flags):
        if not flags & 128:
            return False
        table = read(3 * (2 << (flags & 7)))
        require(table[::3] == table[1::3] == table[2::3], "non-gray palette entry")
        return True

    require(read(6) == b"GIF89a", "GIF89a header required")
    w, h, flags, _, _ = struct.unpack("<HHBBB", read(7))
    require((w, h) == size, f"canvas {w}x{h}, expected {size}")
    global_table = palette(flags)
    count, loops, delay = 0, [], None
    while True:
        marker = read(1)
        if marker == b";":
            break
        if marker == b"!":
            kind = read(1)[0]
            data = chunks()
            if kind == 249:
                require(len(data) == 1 and len(data[0]) == 4, "bad control extension")
                flags, delay, _ = struct.unpack("<BHB", data[0])
                require(not flags & 1, f"transparency enabled at {count}")
            elif kind == 255 and data and data[0] in (b"NETSCAPE2.0", b"ANIMEXTS1.0"):
                require(len(data) == 2 and data[1][:1] == b"\x01", "bad loop extension")
                loops.append(struct.unpack("<H", data[1][1:])[0])
            continue
        require(marker == b",", f"unexpected block {marker!r}")
        left, top, width, height, flags = struct.unpack("<HHHHB", read(9))
        box = left, top, width, height
        require(box == (0, 0, w, h), f"frame {count}: partial image {box}")
        require(palette(flags) or global_table, "missing color table")
        require(delay is not None and delay * 10 == ms, f"frame {count}: delay {delay} cs")
        delay = None
        read(1)
        require(chunks(), "missing image data")
        count += 1
    require(loops == [0], f"infinite loop required, got {loops}")
    require(count >= 2, "not animated")

    frames = []
    src.seek(0)
    with Image.open(src, formats=["GIF"]) as gif:
        require(gif.n_frames == count and gif.info.get("loop") == 0, "decoder mismatch")
        for i in range(count):
            gif.seek(i)
            require(gif.info.get("duration") == ms, f"frame {i}: decoded delay")
            raw = gif.convert("RGB").tobytes()
            require(len(raw) == 3*w*h and raw[::3] == raw[1::3] == raw[2::3],
                    f"frame {i}: decoded RGB data")
            frames.append(raw[::3])
    steps = [sum(abs(x-y) for x, y in zip(a, b)) for a, b in
             zip(frames, frames[1:] + frames[:1])]
    require(max(steps) > 0, "no visible animation")
    print(f"{path}: GIF89a {w}x{h}, {count} full frames x {ms} ms = {count*ms} ms, "
          f"loop=0, opaque grayscale, {3*w*h} RGB bytes/frame")
    print(f"  {len(set(frames))} unique frames, {steps.count(0)} identical transitions, "
          f"sum of abs pixel changes: median {statistics.median(steps[:-1]):g}, "
          f"max internal {max(steps[:-1])}, last to first {steps[-1]}")


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("files", nargs="+", type=Path)
    cli.add_argument("--size", nargs=2, type=int, default=(25, 16), metavar=("W", "H"))
    cli.add_argument("--ms", type=int, default=20)
    args = cli.parse_args()
    failed = False
    for file in args.files:
        try:
            verify(file, tuple(args.size), args.ms)
        except (ValueError, OSError, EOFError, struct.error) as error:
            print(f"{file}: FAILED: {error}")
            failed = True
    raise SystemExit(int(failed))
