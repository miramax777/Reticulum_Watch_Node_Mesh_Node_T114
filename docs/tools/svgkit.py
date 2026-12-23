"""Tiny SVG helpers used by make_diagrams.py (no third-party dependencies)."""
from xml.sax.saxutils import escape

FONT = "Helvetica, Arial, 'DejaVu Sans', sans-serif"
MONO = "'SF Mono', Menlo, Consolas, 'DejaVu Sans Mono', monospace"

PALETTE = {
    "watch": ("#e8f7ec", "#2e9e4f"),
    "node": ("#e8f0fd", "#2f6fdb"),
    "net": ("#f1ecfa", "#7a5cc7"),
    "store": ("#fff3e0", "#d98a1c"),
    "phone": ("#f3f3f3", "#777777"),
    "warn": ("#fdecec", "#d64545"),
    "plain": ("#ffffff", "#555555"),
}


class Svg:
    def __init__(self, w, h, title):
        self.w, self.h, self.title = w, h, title
        self.parts = []

    def add(self, s):
        self.parts.append(s)

    def text(self, x, y, s, size=13, weight="normal", fill="#222", anchor="start", mono=False, italic=False):
        fam = MONO if mono else FONT
        st = ' font-style="italic"' if italic else ""
        self.add(f'<text x="{x}" y="{y}" font-family="{fam}" font-size="{size}" font-weight="{weight}" '
                 f'fill="{fill}" text-anchor="{anchor}"{st}>{escape(s)}</text>')

    def box(self, x, y, w, h, title=None, lines=(), kind="plain", size=12, title_size=14, mono_lines=False, rx=10, dash=False):
        fill, stroke = PALETTE[kind]
        d = ' stroke-dasharray="6 4"' if dash else ""
        self.add(f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="{rx}" fill="{fill}" stroke="{stroke}" stroke-width="1.6"{d}/>')
        ty = y + 8
        if title:
            ty += title_size
            self.text(x + w / 2, ty, title, size=title_size, weight="bold", fill=stroke, anchor="middle")
            ty += 6
        for ln in lines:
            ty += size + 4
            self.text(x + 10, ty, ln, size=size, mono=mono_lines)

    def arrow(self, x1, y1, x2, y2, label=None, color="#444", dash=False, both=False, lsize=11, loff=(0, -6), anchor="middle"):
        d = ' stroke-dasharray="6 4"' if dash else ""
        ms = ' marker-start="url(#ah)"' if both else ""
        self.add(f'<line x1="{x1}" y1="{y1}" x2="{x2}" y2="{y2}" stroke="{color}" stroke-width="1.8"{d} marker-end="url(#ah)"{ms}/>')
        if label:
            self.text((x1 + x2) / 2 + loff[0], (y1 + y2) / 2 + loff[1], label, size=lsize, fill=color, anchor=anchor)

    def line(self, x1, y1, x2, y2, color="#999", dash=True, width=1.2):
        d = ' stroke-dasharray="4 4"' if dash else ""
        self.add(f'<line x1="{x1}" y1="{y1}" x2="{x2}" y2="{y2}" stroke="{color}" stroke-width="{width}"{d}/>')

    def render(self):
        head = (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {self.w} {self.h}" width="{self.w}" height="{self.h}" '
                f'role="img" aria-label="{escape(self.title)}">'
                '<defs><marker id="ah" viewBox="0 0 10 10" refX="9" refY="5" markerWidth="8" markerHeight="8" orient="auto-start-reverse">'
                '<path d="M0,0 L10,5 L0,10 z" fill="#444"/></marker></defs>'
                f'<rect width="{self.w}" height="{self.h}" fill="#ffffff"/>')
        return head + "".join(self.parts) + "</svg>\n"


def sequence(title, actors, steps, width=1000, col_gap=None, top=90, row=44, actor_kinds=None, actor_w=150):
    """actors: list of names. steps: ('msg', a, b, label[, dashed]) | ('note', actor, text) | ('sep', text)."""
    n = len(actors)
    margin = 90
    gap = (width - 2 * margin) / (n - 1) if n > 1 else 0
    xs = [margin + i * gap for i in range(n)]
    height = top + row * (len(steps) + 1) + 40
    s = Svg(width, height, title)
    s.text(width / 2, 30, title, size=18, weight="bold", anchor="middle")
    kinds = actor_kinds or ["plain"] * n
    for x, name, k in zip(xs, actors, kinds):
        fill, stroke = PALETTE[k]
        s.add(f'<rect x="{x - actor_w / 2}" y="46" width="{actor_w}" height="30" rx="8" fill="{fill}" stroke="{stroke}" stroke-width="1.6"/>')
        s.text(x, 66, name, size=13, weight="bold", fill=stroke, anchor="middle")
        s.line(x, 78, x, height - 20)
    y = top + 10
    for st in steps:
        kind = st[0]
        if kind == "msg":
            _, a, b, label = st[:4]
            dashed = len(st) > 4 and st[4]
            xa, xb = xs[actors.index(a)], xs[actors.index(b)]
            if a == b:
                s.add(f'<path d="M{xa},{y} h40 v18 h-40" fill="none" stroke="#444" stroke-width="1.8" marker-end="url(#ah)"/>')
                s.text(xa + 48, y + 12, label, size=11, anchor="start")
            else:
                off = 6 if xb > xa else -6
                s.arrow(xa + off * 0, y, xb, y, label, dash=dashed, loff=(0, -6))
        elif kind == "note":
            _, a, text = st
            xa = xs[actors.index(a)]
            w = max(150, 7.2 * len(text) + 16)
            s.add(f'<rect x="{xa - w / 2}" y="{y - 14}" width="{w}" height="26" rx="6" fill="#fffbe6" stroke="#d6c36a"/>')
            s.text(xa, y + 4, text, size=11, anchor="middle")
        elif kind == "sep":
            s.add(f'<line x1="30" y1="{y}" x2="{width - 30}" y2="{y}" stroke="#bbb" stroke-dasharray="2 5"/>')
            s.add(f'<rect x="{width / 2 - 7.2 * len(st[1]) / 2 - 8}" y="{y - 11}" width="{7.2 * len(st[1]) + 16}" height="22" fill="#fff"/>')
            s.text(width / 2, y + 4, st[1], size=12, weight="bold", fill="#666", anchor="middle")
        y += row
    return s.render()
