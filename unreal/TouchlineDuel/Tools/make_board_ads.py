# Draws the LED board and banner artwork, Tools/textures/T_Boards.png. Needs Pillow. All names are invented.
import os
from PIL import Image, ImageDraw, ImageFont

W, ROW = 2048, 128
CORAL, SKY, NAVY, CREAM = (226, 72, 52), (74, 164, 224), (14, 26, 52), (246, 240, 226)
# text, background, letters, accent
ROWS = [
    ("NORTHWIND AIR", (10, 40, 92), (255, 255, 255), (70, 190, 255)),
    ("KITE BANK", (240, 196, 40), (20, 24, 40), (214, 60, 40)),
    ("TOUCHLINE DUEL", (12, 14, 18), (255, 255, 255), (60, 230, 150)),
    ("COPPERLEAF TEA", (20, 74, 52), (250, 226, 180), (222, 128, 60)),
    ("FIZZLE POP", (214, 38, 86), (255, 255, 255), (255, 214, 60)),
    ("BLUE HERON RAIL", (236, 240, 244), (18, 70, 130), (40, 140, 200)),
    ("CORAL TILL THE END", CORAL, CREAM, CREAM),
    ("SKY IS OURS", SKY, NAVY, CREAM),
]


def font(size):
    for name in ("arialbd.ttf", "DejaVuSans-Bold.ttf"):
        try:
            return ImageFont.truetype(name, size)
        except OSError:
            pass
    return ImageFont.load_default(size)


sheet = Image.new("RGB", (W, ROW * len(ROWS)))
for i, (text, back, ink, accent) in enumerate(ROWS):
    row = Image.new("RGB", (W, ROW), back)
    d = ImageDraw.Draw(row)
    if i < 6:
        # A slanted flash at each end keeps repeats apart.
        for x in (0, W - 210):
            d.polygon([(x + 70, 0), (x + 150, 0), (x + 90, ROW), (x + 10, ROW)], fill=accent)
            d.polygon([(x + 170, 0), (x + 195, 0), (x + 135, ROW), (x + 110, ROW)], fill=accent)
    else:
        for y in (0, ROW - 14):
            d.rectangle([0, y, W, y + 14], fill=accent)
    face = font(92)
    box = d.textbbox((0, 0), text, font=face)
    width = box[2] - box[0]
    word = Image.new("L", (width + 8, ROW), 0)
    ImageDraw.Draw(word).text((4 - box[0], (ROW - (box[3] - box[1])) // 2 - box[1]), text, font=face, fill=255)
    word = word.resize((min(1480, int(width * 1.35)), ROW), Image.LANCZOS)
    row.paste(Image.new("RGB", word.size, ink), ((W - word.width) // 2, 0), word)
    sheet.paste(row, (0, i * ROW))
sheet.save(os.path.join(os.path.dirname(os.path.abspath(__file__)), "textures", "T_Boards.png"))
