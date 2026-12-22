# Writes the tileable source textures used by make_stadium_materials.py. Needs numpy + Pillow.
import os
import numpy as np
from PIL import Image, ImageDraw, ImageFont

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "textures")
os.makedirs(OUT, exist_ok=True)
rng = np.random.default_rng(7)

def noise(n, lo, hi):
    """Tileable band-limited noise in 0..1 (FFT filtered, so edges wrap)."""
    f = np.fft.fftfreq(n) * n
    r = np.sqrt(f[None, :] ** 2 + f[:, None] ** 2)
    band = ((r >= lo) & (r <= hi)).astype(float)
    a = np.real(np.fft.ifft2(np.fft.fft2(rng.standard_normal((n, n))) * band))
    a -= a.min()
    return a / a.max()

def save(name, a):
    Image.fromarray(np.clip(a * 255, 0, 255).astype(np.uint8)).convert("RGB").save(os.path.join(OUT, name))

def normal_from(height, strength):
    dx = (np.roll(height, -1, 1) - np.roll(height, 1, 1)) * strength
    dy = (np.roll(height, -1, 0) - np.roll(height, 1, 0)) * strength
    n = np.dstack([-dx, -dy, np.ones_like(height)])
    n /= np.linalg.norm(n, axis=2, keepdims=True)
    return n * 0.5 + 0.5

# Grass: thousands of short blades stamped with wrap-around.
N = 1024
g = noise(N, 2, 24) * 0.35 + 0.2
for _ in range(26000):
    x, y = rng.integers(0, N), rng.integers(0, N)
    ang = rng.normal(-np.pi / 2, 0.7)
    length = int(rng.integers(10, 30))
    shade = rng.uniform(0.25, 1.0)
    t = np.arange(length)
    xs = (x + np.cos(ang) * t).astype(int) % N
    ys = (y + np.sin(ang) * t).astype(int) % N
    val = shade * (0.6 + 0.4 * t / length)
    for o in (0, 1):
        g[ys, (xs + o) % N] = val
g = (g - g.mean()) * (0.17 / g.std()) + 0.5
save("T_Grass_D.png", g)
save("T_Grass_N.png", normal_from(np.clip(g, 0, 1), 1.6))

# Concrete: blotches, grit and formwork seams.
c = 0.5 + (noise(512, 1, 10) - 0.5) * 0.45 + (noise(512, 60, 250) - 0.5) * 0.35
c[::256, :] *= 0.55
c[:, ::256] *= 0.55
save("T_Concrete.png", c)

# Perimeter LED boards: invented sponsors, white on black (tinted per board in the material).
W, H = 2048, 128
board = Image.new("L", (W, H), 0)
d = ImageDraw.Draw(board)
font = None
for path in ("/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf", "DejaVuSans-Bold.ttf", "arialbd.ttf"):
    try:
        font = ImageFont.truetype(path, 66)
        break
    except OSError:
        pass
font = font or ImageFont.load_default(66)
names = ["TOUCHLINE", "NORTHWIND AIR", "VOLTA COLA", "KITE BANK"]
slot = W // len(names)
for i, name in enumerate(names):
    box = d.textbbox((0, 0), name, font=font)
    w, h = box[2] - box[0], box[3] - box[1]
    scale = min(1.0, (slot - 50) / w)
    word = Image.new("L", (w, h), 0)
    ImageDraw.Draw(word).text((-box[0], -box[1]), name, font=font, fill=255)
    word = word.resize((int(w * scale), h))
    board.paste(word, (i * slot + (slot - word.width) // 2, (H - h) // 2))
    d.rectangle([i * slot, 24, i * slot + 8, H - 24], fill=255)
board.convert("RGB").save(os.path.join(OUT, "T_AdBoard.png"))
print("textures written to", OUT)
