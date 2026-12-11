#!/usr/bin/env python3
"""生成 mdpad.ico。

不依赖任何图形库：自己栅格化（4x 超采样抗锯齿）再手写 PNG / ICO 容器。
配色和形状都集中在下面几个常量里，改完直接重跑即可。

    python tools/make_icon.py src/mdpad.ico
"""

import binascii
import struct
import sys
import zlib

# --- 外观 ---------------------------------------------------------------
BG_TOP = (0x2E, 0x3C, 0x58)      # 底色渐变：上
BG_BOTTOM = (0x18, 0x21, 0x33)   # 底色渐变：下
FG_TOP = (0xFF, 0xFF, 0xFF)      # 字形：上
FG_BOTTOM = (0xD7, 0xE0, 0xEE)   # 字形：下（底部略压暗，有体积感）

CORNER = 0.185   # 圆角半径（相对边长）
STROKE = 0.118   # M 的线宽（相对边长）
# M 的五个顶点，x/y 都归一化到 0..1；中间下凹到 0.57
M_POINTS = [(0.255, 0.745), (0.255, 0.255), (0.500, 0.570),
            (0.745, 0.255), (0.745, 0.745)]

SIZES = [16, 24, 32, 48, 64, 128, 256]
SS = 4  # 每个方向的超采样数


def lerp(a, b, t):
    return tuple(int(round(a[i] + (b[i] - a[i]) * t)) for i in range(3))


def dist_to_segment(px, py, ax, ay, bx, by):
    dx, dy = bx - ax, by - ay
    dd = dx * dx + dy * dy
    t = 0.0 if dd == 0 else ((px - ax) * dx + (py - ay) * dy) / dd
    t = max(0.0, min(1.0, t))
    ex, ey = ax + t * dx - px, ay + t * dy - py
    return (ex * ex + ey * ey) ** 0.5


def inside_round_rect(x, y, w, h, r):
    """点是否在圆角矩形内（坐标已是 0..1 归一化）。"""
    cx = min(max(x, r), 1.0 - r)
    cy = min(max(y, r), 1.0 - r)
    dx, dy = x - cx, y - cy
    return dx * dx + dy * dy <= r * r


def render(size):
    """返回 (w, h, RGBA bytes)。"""
    n = size * SS
    half = STROKE * 0.5
    pts = [(x * n, y * n) for x, y in M_POINTS]
    inv = 1.0 / n

    samples = SS * SS
    bg_cov = bytearray(size * size)   # 0..samples
    fg_cov = bytearray(size * size)   # 0..bg_cov（字形必落在背景内）
    for py in range(size):
        for px in range(size):
            bg = 0
            fg = 0
            for sy in range(SS):
                for sx in range(SS):
                    x = (px * SS + sx + 0.5) * inv
                    y = (py * SS + sy + 0.5) * inv
                    if not inside_round_rect(x, y, 1.0, 1.0, CORNER):
                        continue
                    bg += 1
                    # 字形：到折线的距离小于半线宽即算填充（含圆头）
                    fx, fy = x * n, y * n
                    for i in range(len(pts) - 1):
                        if dist_to_segment(fx, fy, pts[i][0], pts[i][1],
                                           pts[i + 1][0], pts[i + 1][1]) <= half * n:
                            fg += 1
                            break
            bg_cov[py * size + px] = bg
            fg_cov[py * size + px] = fg

    out = bytearray(size * size * 4)
    for py in range(size):
        ty = py / max(1, size - 1)
        bgc = lerp(BG_TOP, BG_BOTTOM, ty)
        fgc = lerp(FG_TOP, FG_BOTTOM, ty)
        for px in range(size):
            i = py * size + px
            a = bg_cov[i] / samples
            if a <= 0:
                continue
            c = bgc
            if fg_cov[i]:
                c = lerp(bgc, fgc, min(1.0, fg_cov[i] / bg_cov[i]))
            o = i * 4
            out[o] = c[0]
            out[o + 1] = c[1]
            out[o + 2] = c[2]
            out[o + 3] = int(round(a * 255))
    return size, size, bytes(out)


def png_bytes(w, h, rgba):
    raw = bytearray()
    stride = w * 4
    for y in range(h):
        raw.append(0)  # filter type 0
        raw += rgba[y * stride:(y + 1) * stride]

    def chunk(tag, data):
        c = struct.pack('>I', len(data)) + tag + data
        return c + struct.pack('>I', binascii.crc32(tag + data) & 0xFFFFFFFF)

    ihdr = struct.pack('>IIBBBBB', w, h, 8, 6, 0, 0, 0)
    return (b'\x89PNG\r\n\x1a\n'
            + chunk(b'IHDR', ihdr)
            + chunk(b'IDAT', zlib.compress(bytes(raw), 9))
            + chunk(b'IEND', b''))


def dib_bytes(w, h, rgba):
    """32 位 BMP（ICO 内嵌格式）：BITMAPINFOHEADER + BGRA 倒序 + AND 掩码。"""
    stride = w * 4
    pixels = bytearray()
    for y in range(h - 1, -1, -1):
        for x in range(w):
            o = (y * w + x) * 4
            r, g, b, a = rgba[o], rgba[o + 1], rgba[o + 2], rgba[o + 3]
            pixels += bytes((b, g, r, a))

    mask_row = ((w + 31) // 32) * 4          # AND 掩码每行按 4 字节对齐
    mask = bytearray()
    for y in range(h - 1, -1, -1):
        row = bytearray(mask_row)
        for x in range(w):
            if rgba[(y * w + x) * 4 + 3] == 0:
                row[x >> 3] |= 0x80 >> (x & 7)   # 1 = 透明
        mask += row

    hdr = struct.pack('<IiiHHIIiiII', 40, w, h * 2, 1, 32, 0,
                      len(pixels) + len(mask), 0, 0, 0, 0)
    return hdr + bytes(pixels) + bytes(mask)


def build_ico(images):
    count = len(images)
    dir_entries = bytearray()
    blobs = bytearray()
    offset = 6 + 16 * count
    for size, w, h, rgba in images:
        blob = png_bytes(w, h, rgba) if size >= 256 else dib_bytes(w, h, rgba)
        dir_entries += struct.pack('<BBBBHHII', size if size < 256 else 0,
                                   size if size < 256 else 0, 0, 0, 1, 32,
                                   len(blob), offset)
        blobs += blob
        offset += len(blob)
    return struct.pack('<HHH', 0, 1, count) + bytes(dir_entries) + bytes(blobs)


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else 'mdpad.ico'
    images = []
    for s in SIZES:
        w, h, rgba = render(s)
        images.append((s, w, h, rgba))
        print(f'  {s}x{s}')
    data = build_ico(images)
    with open(path, 'wb') as f:
        f.write(data)
    print(f'写出 {path}（{len(data)} 字节）')


if __name__ == '__main__':
    main()
