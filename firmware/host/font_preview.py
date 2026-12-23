# Preview of the node screen font (t114/font_cyr.cpp from host/font_glyphs.py):
#   python3 host/font_preview.py "АБВГД ЁЖЗИЙ T114" "абв" -> font_preview.png (OUT=... for another file)
# Needs Pillow and the Heltec BSP (glcdfont.c of Adafruit GFX) from the sandbox ARM setup.
import re, sys
import os; sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import font_glyphs as glyphs
from PIL import Image, ImageDraw
src = open("/tmp/ard/sketchbook/hardware/heltec/nrf52/libraries/Adafruit-GFX/glcdfont.c").read()
body = src[src.index("{", src.index("font[]")) + 1: src.index("};", src.index("font[]"))]
data = [int(x, 16) for x in re.findall(r"0x[0-9A-Fa-f]{2}", body)]
def classic(ch):
    o = ord(ch) * 5
    cols = data[o:o + 5]
    return [''.join('#' if cols[c] >> r & 1 else '.' for c in range(5)) for r in range(8)]
def glyph(code):
    if code < 0x80: return classic(chr(code))
    if code in glyphs.LATIN: return classic(glyphs.LATIN[code])
    return glyphs.G.get(code, classic('?'))
lines = sys.argv[1:]
S = 6
W = max(len(l) for l in lines) * 6 * S + 20
H = len(lines) * 10 * S + 20
img = Image.new("RGB", (W, H), "black")
d = ImageDraw.Draw(img)
for li, text in enumerate(lines):
    for ci, ch in enumerate(text):
        rows = glyph(ord(ch))
        for r in range(8):
            for c in range(5):
                if rows[r][c] == '#':
                    x = 10 + (ci * 6 + c) * S; y = 10 + (li * 10 + r) * S
                    d.rectangle([x, y, x + S - 2, y + S - 2], fill="white")
img.save(os.environ.get("OUT", "font_preview.png"))
print(img.size)
