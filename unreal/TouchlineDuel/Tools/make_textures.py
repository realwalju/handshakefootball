# Writes the tileable source textures used by make_stadium_materials.py. Needs numpy + Pillow.
import os
import numpy as np
from PIL import Image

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

# Concrete: blotches, grit and formwork seams.
c = 0.5 + (noise(512, 1, 10) - 0.5) * 0.45 + (noise(512, 60, 250) - 0.5) * 0.35
c[::256, :] *= 0.55
c[:, ::256] *= 0.55
save("T_Concrete.png", c)
print("textures written to", OUT)
