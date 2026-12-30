#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0

"""Compare a P6 RGB PPM frame with the 2-bit grayscale DMG Acid2 reference PNG."""

from __future__ import annotations

import argparse
import struct
import sys
import zlib
from pathlib import Path


def read_reference_png(path: Path) -> tuple[int, int, list[int]]:
    data = path.read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError(f"{path}: not a PNG file")

    width = height = bit_depth = color_type = interlace = None
    compressed = bytearray()
    offset = 8
    while offset < len(data):
        if offset + 12 > len(data):
            raise ValueError(f"{path}: truncated PNG chunk")
        chunk_size = struct.unpack_from(">I", data, offset)[0]
        chunk_type = data[offset + 4 : offset + 8]
        chunk_start = offset + 8
        chunk_end = chunk_start + chunk_size
        if chunk_end + 4 > len(data):
            raise ValueError(f"{path}: truncated PNG data")
        chunk = data[chunk_start:chunk_end]

        if chunk_type == b"IHDR":
            (
                width,
                height,
                bit_depth,
                color_type,
                compression,
                filtering,
                interlace,
            ) = struct.unpack(">IIBBBBB", chunk)
            if compression != 0 or filtering != 0:
                raise ValueError(f"{path}: unsupported PNG compression/filter method")
        elif chunk_type == b"IDAT":
            compressed.extend(chunk)
        elif chunk_type == b"IEND":
            break
        offset = chunk_end + 4

    if (bit_depth, color_type, interlace) != (2, 0, 0):
        raise ValueError(
            f"{path}: expected non-interlaced 2-bit grayscale PNG, got "
            f"depth={bit_depth}, color_type={color_type}, interlace={interlace}"
        )

    row_bytes = (width * bit_depth + 7) // 8
    decoded = zlib.decompress(compressed)
    expected_size = height * (row_bytes + 1)
    if len(decoded) != expected_size:
        raise ValueError(f"{path}: unexpected decompressed image size")

    pixels: list[int] = []
    previous = bytearray(row_bytes)
    cursor = 0
    for _ in range(height):
        filter_type = decoded[cursor]
        cursor += 1
        row = bytearray(decoded[cursor : cursor + row_bytes])
        cursor += row_bytes

        for index in range(row_bytes):
            left = row[index - 1] if index else 0
            above = previous[index]
            upper_left = previous[index - 1] if index else 0

            if filter_type == 1:  # Sub
                row[index] = (row[index] + left) & 0xFF
            elif filter_type == 2:  # Up
                row[index] = (row[index] + above) & 0xFF
            elif filter_type == 3:  # Average
                row[index] = (row[index] + ((left + above) // 2)) & 0xFF
            elif filter_type == 4:  # Paeth
                prediction = left + above - upper_left
                distances = (
                    abs(prediction - left),
                    abs(prediction - above),
                    abs(prediction - upper_left),
                )
                predictor = (
                    left
                    if distances[0] <= distances[1] and distances[0] <= distances[2]
                    else above
                    if distances[1] <= distances[2]
                    else upper_left
                )
                row[index] = (row[index] + predictor) & 0xFF
            elif filter_type != 0:
                raise ValueError(f"{path}: unsupported PNG filter {filter_type}")

        for x in range(width):
            packed = row[(x * 2) // 8]
            shift = 6 - ((x * 2) % 8)
            pixels.append(((packed >> shift) & 0x03) * 85)
        previous = row

    return width, height, pixels


def read_ppm(path: Path) -> tuple[int, int, list[int]]:
    data = path.read_bytes()
    cursor = 0

    def token() -> bytes:
        nonlocal cursor
        while cursor < len(data):
            if data[cursor] in b" \t\r\n":
                cursor += 1
            elif data[cursor] == ord("#"):
                end = data.find(b"\n", cursor)
                cursor = len(data) if end == -1 else end + 1
            else:
                break
        start = cursor
        while cursor < len(data) and data[cursor] not in b" \t\r\n#":
            cursor += 1
        if start == cursor:
            raise ValueError(f"{path}: malformed PPM header")
        return data[start:cursor]

    if token() != b"P6":
        raise ValueError(f"{path}: expected binary P6 PPM")
    width = int(token())
    height = int(token())
    maximum = int(token())
    if maximum != 255:
        raise ValueError(f"{path}: expected 8-bit PPM channels")
    if cursor >= len(data) or data[cursor] not in b" \t\r\n":
        raise ValueError(f"{path}: missing PPM pixel-data separator")
    cursor += 1

    rgb = data[cursor:]
    if len(rgb) != width * height * 3:
        raise ValueError(f"{path}: unexpected PPM pixel-data size")
    pixels = []
    for index in range(0, len(rgb), 3):
        red, green, blue = rgb[index : index + 3]
        if red != green or green != blue:
            raise ValueError(f"{path}: expected grayscale RGB pixels")
        pixels.append(red)
    return width, height, pixels


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Compare a rendered DMG Acid2 frame with its reference image."
    )
    parser.add_argument("reference_png", type=Path)
    parser.add_argument("rendered_ppm", type=Path)
    args = parser.parse_args()

    try:
        ref_width, ref_height, expected = read_reference_png(args.reference_png)
        out_width, out_height, actual = read_ppm(args.rendered_ppm)
    except (OSError, ValueError, zlib.error) as error:
        print(f"ERROR: {error}", file=sys.stderr)
        return 2

    if (ref_width, ref_height) != (out_width, out_height):
        print(
            f"FAIL: size mismatch, expected {ref_width}x{ref_height}, "
            f"got {out_width}x{out_height}"
        )
        return 1

    mismatches = [
        index
        for index, (expected_pixel, actual_pixel) in enumerate(zip(expected, actual))
        if expected_pixel != actual_pixel
    ]
    if not mismatches:
        print(f"PASS: {ref_width}x{ref_height}, 0 pixel differences")
        return 0

    bounds = (
        min(index % ref_width for index in mismatches),
        min(index // ref_width for index in mismatches),
        max(index % ref_width for index in mismatches),
        max(index // ref_width for index in mismatches),
    )
    print(
        f"FAIL: {len(mismatches)}/{len(expected)} pixels differ "
        f"({len(mismatches) / len(expected):.1%}); bounds={bounds}"
    )
    return 1


if __name__ == "__main__":
    raise SystemExit(main())
