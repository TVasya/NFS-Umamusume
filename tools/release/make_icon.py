"""make_icon.py - the extractor's icon in the style of UG2's NFS icon: grey square, a white bar over slanted heavy
white letters, a stepped white bar under them (laid out from the remastered UG2 logo Vasya found, 640 px).

  python make_icon.py [--text UMA] [--font <ttf>] [--slant 0.42] [--out <ico>] [--preview <png>]

Font: Russo One (OFL, already shipped for the logos), slanted and widened; UG2's own is SerpentineSansICG
(commercial, not on this PC)."""
import argparse
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[2]
FONT = ROOT / "tools" / "extractor" / "data" / "fonts" / "RussoOne-Regular.ttf"
BG, WHITE = (0x5a, 0x5a, 0x5a, 255), (255, 255, 255, 255)
SIZES = (16, 24, 32, 48, 64, 128, 256)


def draw(size, text, font_path, slant, ss=8):
    """One icon image, laid out on the remastered UG2 logo's 640 px grid (Vasya, 2026-12-10), supersampled."""
    W = size * ss
    u = W / 640
    P = lambda pts: [(x * u, y * u) for x, y in pts]
    img = Image.new("RGBA", (W, W), BG)
    d = ImageDraw.Draw(img)
    # top bar: a parallelogram leaning with the letters
    d.polygon(P([(68, 200), (618, 200), (600, 221), (50, 221)]), fill=WHITE)
    # bottom bar: thick on the left (its end cut the other way), a slope down, then thin to the right
    d.polygon(P([(5, 420), (235, 420), (255, 440), (545, 440), (545, 460), (35, 460)]), fill=WHITE)
    # letters: cap height 255 .. 385, x 8 .. 632
    cap_top, cap_bot, x_l, x_r = 255 * u, 385 * u, 8 * u, 632 * u
    f = ImageFont.truetype(str(font_path), 400)
    l, t, r, b = f.getbbox(text)
    txt = Image.new("L", (r + 40, b + 40), 0)
    ImageDraw.Draw(txt).text((20 - l, 20 - t), text, font=f, fill=255, stroke_width=6, stroke_fill=255)
    txt = txt.crop(txt.getbbox())
    h = cap_bot - cap_top
    w = (x_r - x_l) - slant * h
    txt = txt.resize((max(1, round(w)), max(1, round(h))), Image.LANCZOS)
    # shear: top moves right by slant * h
    sh = txt.transform((txt.width + round(slant * h) + 2, txt.height), Image.AFFINE,
                       (1, slant, -slant * txt.height, 0, 1, 0), resample=Image.BICUBIC)
    img.paste(WHITE, (round(x_l), round(cap_top)), sh)
    return img.resize((size, size), Image.LANCZOS)


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument("--text", default="UMA")
    ap.add_argument("--font", default=str(FONT))
    ap.add_argument("--slant", type=float, default=0.42)
    ap.add_argument("--out", default=str(ROOT / "tools" / "extractor" / "window" / "UmaExtractor.ico"))
    ap.add_argument("--preview")
    a = ap.parse_args(argv)
    imgs = [draw(s, a.text, a.font, a.slant) for s in SIZES]
    imgs[-1].save(a.out, sizes=[(s, s) for s in SIZES], append_images=imgs[:-1])
    print(f"{a.out}: {', '.join(map(str, SIZES))} px")
    if a.preview:
        big = [im.resize((256, 256), Image.NEAREST) for im in imgs[:3]] + [imgs[-1]]
        sheet = Image.new("RGBA", (256 * len(big) + 16 * (len(big) - 1), 256), (30, 30, 30, 255))
        for i, im in enumerate(big):
            sheet.paste(im, (i * 272, 0))
        sheet.save(a.preview)


if __name__ == "__main__":
    main()
