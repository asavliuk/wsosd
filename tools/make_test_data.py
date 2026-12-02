#!/usr/bin/env python3
"""Генерує синтетичні тестові дані у форматі Walksnail:
   <out>/AvatarG0001.mp4  (потрібен ffmpeg у PATH)
   <out>/AvatarG0001.osd  (мітка Betaflight, ~20 Гц)
   <out>/AvatarG0001.srt
   <out>/fonts/*.png      (аркуші шрифту Walksnail; з шрифту HDZero 16x32, якщо його вказано)

використання: make_test_data.py ПАПКА [--seconds N] [--size ШxВ] [--fps N] [--hdzero-font PNG]
"""
import argparse
import os
import struct
import subprocess

GRID_W, GRID_H = 53, 20


def put_text(cells, row, col, text):
    for i, ch in enumerate(text):
        if 0 <= col + i < GRID_W:
            cells[row * GRID_W + col + i] = ord(ch)


def make_osd(path, seconds, hz=20):
    frames = []
    n = int(seconds * hz)
    for i in range(n):
        t_ms = int(i * 1000 / hz)
        cells = [0] * (GRID_W * GRID_H)
        volt = 16.8 - 2.0 * i / max(n - 1, 1)
        put_text(cells, 1, 2, "%.1fV" % volt)
        put_text(cells, 1, 44, "RSSI %2d" % (90 - (i % 30)))
        put_text(cells, 17, 2, "%02d:%02d" % (t_ms // 60000, (t_ms // 1000) % 60))
        put_text(cells, 17, 40, "ALT %3dM" % (i % 120))
        put_text(cells, 18, 20, "WSOSD TEST FRAME %4d" % i)
        # кілька не-ASCII символів (друга сторінка) і зона прицілу
        cells[10 * GRID_W + 26] = 0x72
        cells[10 * GRID_W + 25] = 0x71
        cells[10 * GRID_W + 27] = 0x73
        cells[2 * GRID_W + 2] = 256 + 5
        # рухома позначка, щоб було видно синхронізацію
        cells[5 * GRID_W + (i % GRID_W)] = ord('*')
        frames.append((t_ms, cells))
    with open(path, "wb") as f:
        f.write(b"BTFL" + bytes(36))
        for t_ms, cells in frames:
            f.write(struct.pack("<I", t_ms))
            f.write(struct.pack("<%dH" % len(cells), *cells))


def make_srt(path, seconds):
    def ts(t):
        ms = int(round(t * 1000))
        return "%02d:%02d:%02d,%03d" % (ms // 3600000, (ms // 60000) % 60, (ms // 1000) % 60, ms % 1000)

    with open(path, "w", newline="\r\n") as f:
        for i in range(int(seconds * 10)):
            t0, t1 = i / 10, (i + 1) / 10
            f.write("%d\n%s --> %s\n" % (i + 1, ts(t0), ts(t1)))
            f.write("Signal:4 CH:7 FlightTime:%d SBat:%.1fV GBat:12.5V Delay:%dms Bitrate:25.0Mbps Distance:%dm\n\n"
                    % (int(t0), 16.7 - t0 * 0.05, 22 + i % 7, int(t0 * 12)))


def convert_hdzero(src, out_dir):
    """Шрифт HDZero: 16 стовпців x 32 рядки символів 24x36 (512) -> аркуші Walksnail."""
    from PIL import Image
    im = Image.open(src).convert("RGBA")
    # HDZero позначає прозорість середньо-сірим (127,127,127)
    px = im.load()
    for y in range(im.height):
        for x in range(im.width):
            r, g, b, a = px[x, y]
            if (r, g, b) == (127, 127, 127):
                px[x, y] = (0, 0, 0, 0)
    cw, ch = im.width // 16, im.height // 32
    os.makedirs(out_dir, exist_ok=True)
    for (tw, th, name) in [(24, 36, "720p"), (36, 54, "1080p")]:
        sheet = Image.new("RGBA", (tw * 2, th * 256), (0, 0, 0, 0))
        for idx in range(512):
            g = im.crop(((idx % 16) * cw, (idx // 16) * ch, (idx % 16 + 1) * cw, (idx // 16 + 1) * ch))
            if (tw, th) != (cw, ch):
                g = g.resize((tw, th), Image.LANCZOS)
            sheet.paste(g, ((idx // 256) * tw, (idx % 256) * th))
        sheet.save(os.path.join(out_dir, "BTFL_test_%s.png" % name))


def make_font_synthetic(out_dir):
    from PIL import Image, ImageDraw, ImageFont
    os.makedirs(out_dir, exist_ok=True)
    cw, ch = 36, 54
    sheet = Image.new("RGBA", (cw * 2, ch * 256), (0, 0, 0, 0))
    d = ImageDraw.Draw(sheet)
    try:
        font = ImageFont.truetype("DejaVuSansMono-Bold.ttf", 40)
    except OSError:
        font = ImageFont.load_default()
    for code in range(33, 127):
        d.text((cw // 2, code * ch + ch // 2), chr(code), font=font, fill=(255, 255, 255, 255),
               anchor="mm", stroke_width=3, stroke_fill=(0, 0, 0, 255))
    sheet.save(os.path.join(out_dir, "SYNTH_1080p.png"))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("out")
    ap.add_argument("--seconds", type=float, default=20)
    ap.add_argument("--size", default="1920x1080")
    ap.add_argument("--fps", type=int, default=60)
    ap.add_argument("--name", default="AvatarG0001")
    ap.add_argument("--hdzero-font")
    ap.add_argument("--no-video", action="store_true")
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    base = os.path.join(a.out, a.name)
    if not a.no_video:
        subprocess.run(["ffmpeg", "-y", "-loglevel", "error",
                        "-f", "lavfi", "-i", "testsrc2=size=%s:rate=%d" % (a.size, a.fps),
                        "-f", "lavfi", "-i", "sine=frequency=440:sample_rate=48000",
                        "-t", str(a.seconds), "-c:v", "libx264", "-preset", "veryfast", "-crf", "20",
                        "-pix_fmt", "yuv420p", "-c:a", "aac", "-shortest", base + ".mp4"], check=True)
    make_osd(base + ".osd", a.seconds)
    make_srt(base + ".srt", a.seconds)
    fonts = os.path.join(a.out, "fonts")
    if a.hdzero_font:
        convert_hdzero(a.hdzero_font, fonts)
    else:
        make_font_synthetic(fonts)


if __name__ == "__main__":
    main()
