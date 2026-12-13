"""Draw assets/social-preview.png (GitHub's 1280x640 repository card).

    python assets/make-social-preview.py

The colours are read from application/projv_files/theme/projv.json, not typed in here: the card and
the app cannot drift apart, which is the whole reason this is a script and not a screenshot. Change
the theme, run this again, and the card follows.

Fonts are the Windows system set (Segoe UI, Consolas). On another platform, point FONTS at any
sans/mono pair of the same weights.
"""
import io
import json
import os

from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
THEME = json.load(io.open(os.path.join(REPO, "application/projv_files/theme/projv.json"),
                          encoding="utf-8"))["colors"]
C = lambda k: THEME[k]

W, H = 1280, 640
BG, S1, S2 = C("windowBg"), C("menuBarBg"), C("titleBg")
FG, DIM, MUTED = C("text"), C("textDisabled"), C("statusIdle")
BLUE, CYAN, AMBER = C("phaseStreaming"), C("toolTitleColor"), C("statusAwaiting")
RED, GREEN, BORDER = C("phaseError"), C("todoDone"), C("border")

FONTS = r"C:\Windows\Fonts"
f_bold = ImageFont.truetype(os.path.join(FONTS, "segoeuib.ttf"), 96)
f_rule = ImageFont.truetype(os.path.join(FONTS, "segoeuib.ttf"), 28)
f_body = ImageFont.truetype(os.path.join(FONTS, "segoeui.ttf"), 24)
f_small = ImageFont.truetype(os.path.join(FONTS, "segoeui.ttf"), 20)
f_code = ImageFont.truetype(os.path.join(FONTS, "consola.ttf"), 19)

img = Image.new("RGB", (W, H), BG)
d = ImageDraw.Draw(img)

# a vertical wash from the window background to the title-bar plane: flat fills only, so no banding
for y in range(H):
    t = y / (H - 1)
    mix = lambda a, b: int(a * (1 - t) + b * t)
    d.line([(0, y), (W, y)], fill=(mix(int(BG[1:3], 16), int(S2[1:3], 16)),
                                   mix(int(BG[3:5], 16), int(S2[3:5], 16)),
                                   mix(int(BG[5:7], 16), int(S2[5:7], 16))))


def wrap(text, fnt, width):
    words, lines, cur = text.split(), [], ""
    for w in words:
        trial = (cur + " " + w).strip()
        if d.textlength(trial, font=fnt) <= width:
            cur = trial
        else:
            lines.append(cur)
            cur = w
    if cur:
        lines.append(cur)
    return lines


LEFT, COL = 64, 592

# the wordmark: "pro" in text colour, "JV" in the brand blue, an amber rule beneath
y = 120
wpro = d.textlength("pro", font=f_bold)
d.text((LEFT, y), "pro", font=f_bold, fill=FG)
d.text((LEFT + wpro, y), "JV", font=f_bold, fill=BLUE)
d.rectangle([LEFT + 2, y + 142, LEFT + 2 + wpro + 128, y + 146], fill=AMBER)

y = 292
for line in wrap("Make your C++ app agent-native.", f_rule, COL):
    d.text((LEFT, y), line, font=f_rule, fill=FG)
    y += 38
y += 8
for line in wrap("The agent runtime C++ never had: one header, one static library, no runtime to "
                 "install.", f_body, COL):
    d.text((LEFT, y), line, font=f_body, fill=DIM)
    y += 32
y += 10
for line in wrap("One engine, three front-ends, one library.", f_body, COL):
    d.text((LEFT, y), line, font=f_body, fill=MUTED)
    y += 32

y += 16
x = LEFT
for text, accent in (("C++20", BLUE), ("~4 MB", None), ("no runtime", None), ("Windows · Linux", None)):
    tw = d.textlength(text, font=f_small)
    box = [x, y, x + tw + 28, y + 32]
    d.rounded_rectangle(box, radius=16, outline=accent or BORDER, width=2)
    d.text((x + 14, y + 5), text, font=f_small, fill=accent or DIM)
    x = box[2] + 10

# the code card: the real program from example/01_ask.cpp, syntax-coloured in the theme's own hues
cx, cy, cw = 700, 96, 516
lines = [
    [("#include", CYAN), (" <projv/sdk.h>", DIM)],
    [],
    [("int", BLUE), (" main() {", FG)],
    [("  projv::Harness", BLUE), (" h({", FG), (".apiKey", CYAN), (" = key});", FG)],
    [("  std::puts", BLUE), ("(h.", FG), ("ask", CYAN), ("(", FG), ('"hi"', AMBER), (").c_str());", FG)],
    [("}", FG)],
    [],
    [("// that is a whole turn: stream,", MUTED)],
    [("// tools, retries, persistence", MUTED)],
    [],
    [("// example/01_ask.cpp", MUTED)],
]
ch = 34 + 18 + len(lines) * 30 + 12
d.rounded_rectangle([cx, cy, cx + cw, cy + ch], radius=14, fill=S1, outline=BORDER, width=2)
d.rounded_rectangle([cx, cy, cx + cw, cy + 34], radius=14, fill=S2)
d.rectangle([cx, cy + 20, cx + cw, cy + 34], fill=S2)  # square the header's lower corners
d.text((cx + 16, cy + 6), "01_ask.cpp", font=f_small, fill=MUTED)
for i, dot in enumerate((RED, AMBER, GREEN)):
    dot_x = cx + cw - 70 + i * 18
    d.ellipse([dot_x, cy + 12, dot_x + 8, cy + 20], fill=dot)

ty = cy + 34 + 18
for spans in lines:
    tx = cx + 20
    for text, colour in spans:
        d.text((tx, ty), text, font=f_code, fill=colour)
        tx += d.textlength(text, font=f_code)
    ty += 30

d.text((LEFT, 556), "Every line of code in proJV was written by proJV.", font=f_body, fill=MUTED)
d.line([(LEFT, 596), (W - LEFT, 596)], fill=BORDER, width=1)
d.text((LEFT, 604), "github.com/MilesKHuang/proJV", font=f_small, fill=DIM)

out = os.path.join(HERE, "social-preview.png")
img.save(out, "PNG", optimize=True)
print("wrote", out, "%dx%d, %.0f KB" % (W, H, os.path.getsize(out) / 1024))
