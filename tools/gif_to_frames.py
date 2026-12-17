"""Собирает один цикл для ledplay. Исходный GIF проверяется по профилю проекта."""
import argparse
import hashlib
import struct
from pathlib import Path

from PIL import Image
from verify_gif import verify


def decode(path):
    verify(path, (25, 16), 20)
    with Image.open(path, formats=["GIF"]) as gif:
        if gif.n_frames != 60:
            raise ValueError(f"ledplay требует ровно 60 кадров, получено {gif.n_frames}")
        data = bytearray()
        for index in range(60):
            gif.seek(index)
            frame = gif.convert("RGB").tobytes()
            if len(frame) != 1200 or not frame[::3] == frame[1::3] == frame[2::3]:
                raise ValueError(f"Некорректный кадр {index}")
            data.extend(frame)
    if len(data) != 72000:
        raise ValueError("Ожидается 72 000 байт")
    return bytes(data)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("gif", type=Path)
    parser.add_argument("output", type=Path, help="Путь к новому файлу без перезаписи")
    args = parser.parse_args()
    try:
        payload = decode(args.gif)
        with args.output.open("xb") as file:
            file.write(payload)
    except FileExistsError:
        parser.error(f"{args.output} уже существует. Выберите новое имя.")
    except (OSError, EOFError, ValueError, struct.error) as error:
        parser.error(str(error))
    print(f"{len(payload)} bytes, SHA-256 {hashlib.sha256(payload).hexdigest()}  {args.output}")


if __name__ == "__main__":
    main()
