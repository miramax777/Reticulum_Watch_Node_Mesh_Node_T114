#!/usr/bin/env python3
"""Renders mock-ups of the node's TFT screens (docs/img/node-tft*.png, node-tft.gif) with Pillow.

The layouts follow firmware/t114/screen.cpp (240x135 ST7789, config and pairing screens); they are
redrawn mock-ups, not photos. The watch client's screens are documented in its own repository
(https://github.com/miramax777/Reticulum_Watch_ZephOS).
Run: python3 docs/tools/make_tft_images.py
"""
import os
from PIL import Image, ImageDraw, ImageFont

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "img")
os.makedirs(OUT, exist_ok=True)

FONT_DIR = os.environ.get("RETICULIM_FONT_DIR", "/usr/share/fonts/truetype/dejavu/")


def font(size, bold=False, mono=False):
    name = "DejaVuSansMono.ttf" if mono else ("DejaVuSans-Bold.ttf" if bold else "DejaVuSans.ttf")
    return ImageFont.truetype(os.path.join(FONT_DIR, name), size)


CYAN, WHITE, GREEN, YELLOW = (0, 255, 255), (255, 255, 255), (0, 255, 0), (255, 255, 0)


def tft(lines, w=240, h=135):
    """lines: (x, y, text, size, colour) in screen pixels."""
    im = Image.new("RGB", (w, h), (0, 0, 0))
    d = ImageDraw.Draw(im)
    for x, y, s, sz, col in lines:
        d.text((x, y), s, font=font(sz, mono=True), fill=col)
    return im


def framed(im, caption, sub):
    """The screen scaled 3x inside a dark bezel, with a caption under it."""
    z = im.resize((im.width * 3, im.height * 3), Image.NEAREST)
    fr = Image.new("RGB", (z.width + 40, z.height + 100), (245, 245, 247))
    d = ImageDraw.Draw(fr)
    d.rounded_rectangle((8, 8, fr.width - 8, z.height + 32), 14, fill=(30, 30, 34))
    fr.paste(z, (20, 20))
    d.text((fr.width // 2, z.height + 56), caption, font=font(15, True), fill=(40, 40, 46), anchor="mm")
    d.text((fr.width // 2, z.height + 78), sub, font=font(12), fill=(110, 110, 120), anchor="mm")
    return fr


def main():
    off = Image.new("RGB", (240, 135), (0, 0, 0))
    cfg = tft([(6, 4, "Reticulim T114", 13, CYAN), (6, 24, "868.300 MHz", 13, WHITE), (6, 40, "BW125 SF7 CR4/5", 13, WHITE),
               (6, 56, "TX 14 dBm  air 1.0 %", 13, WHITE), (6, 72, "used 0.4 s / 36 s", 12, WHITE),
               (6, 88, "rule 1.0%/14 ok", 12, GREEN), (6, 104, "watch on  msg 2  ct 5", 12, WHITE)])
    ImageDraw.Draw(cfg).rectangle((0, 130, 190, 134), fill=GREEN)  # battery bar
    pairing = tft([(40, 6, "PAIRING", 16, YELLOW), (40, 36, "123 456", 26, WHITE),
                   (14, 78, "Same on the watch?", 13, WHITE), (14, 96, "Hold USER 2 s", 13, CYAN)])
    confirmed = tft([(50, 36, "CONFIRMED", 20, GREEN), (30, 80, "waiting for watch...", 13, WHITE)])
    paired = tft([(70, 46, "PAIRED", 24, GREEN), (20, 90, "level 4 · bond saved", 13, WHITE)])

    cfg.resize((720, 405), Image.NEAREST).save(os.path.join(OUT, "node-tft-config.png"), optimize=True)
    pairing.resize((720, 405), Image.NEAREST).save(os.path.join(OUT, "node-tft-pairing.png"), optimize=True)

    frames = [
        (off, "TFT is off by default", "saves power; LED blinks only for unread messages", 1200),
        (cfg, "Short press USER: config screen (10 s)", "battery bar along the bottom, GPS icon top right", 2200),
        (pairing, "Pairing: press USER to show the code", "compare with the watch, then hold USER 2 s", 2200),
        (confirmed, "Confirmed on the node", "watch finishes the numeric comparison", 1400),
        (paired, "Paired (level 4, bonded)", "later reconnects need no code", 1800),
    ]
    imgs = [framed(im, c, s).convert("P", palette=Image.ADAPTIVE, colors=64) for im, c, s, _ in frames]
    imgs[0].save(os.path.join(OUT, "node-tft.gif"), save_all=True, append_images=imgs[1:],
                 duration=[ms for *_, ms in frames], loop=0, optimize=True, disposal=2)
    print("wrote node-tft-config.png, node-tft-pairing.png, node-tft.gif")


if __name__ == "__main__":
    main()
