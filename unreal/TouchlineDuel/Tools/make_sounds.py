"""Every sound of the match, worked out from nothing: ball, frame, net, whistle and a stadium full of voices.

  python Tools/make_sounds.py                          writes Intermediate/Sounds/*.wav, needs numpy, a minute or two
  python Tools/make_sounds.py S_Murmur S_Goal          only these from the stands (pitch: only those from the pitch)
  python Tools/td.py script Tools/import_sounds.py     brings them into Content/Touchline/Sounds

Loops wrap around: whatever sticks out at the end is added at the beginning."""
import os
import sys
import wave
import zlib
from concurrent.futures import ProcessPoolExecutor

import numpy as np

OUT = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "Intermediate", "Sounds")
PITCH_RATE = 44100
CROWD_RATE = 32000
rng = np.random.default_rng(11)

# Formants of some vowels, Hz.
VOWELS = {
    "a": (760, 1250, 2550, 3500), "o": (480, 850, 2500, 3400), "u": (330, 720, 2350, 3300), "e": (530, 1800, 2550, 3600),
    "i": (300, 2200, 2950, 3700), "uh": (620, 1180, 2500, 3400),
}


def save(name, sound, rate, peak=None, rms=None):
    """Mono or stereo (samples x 2). The crowd is matched by loudness and squeezed, the rest by its peak."""
    sound = sound - sound.mean(axis=0)
    sound = sound * (peak / np.abs(sound).max() if peak else rms / np.sqrt((sound ** 2).mean()))
    if rms:
        loud = np.abs(sound) > 0.6  # only the very tops are rounded off
        sound[loud] = np.sign(sound[loud]) * (0.6 + 0.38 * np.tanh((np.abs(sound[loud]) - 0.6) / 0.38))
    else:
        n = rate // 2000  # no click before the sound itself
        sound[:n] *= np.linspace(0, 1, n).reshape(-1, *[1] * (sound.ndim - 1))
    with wave.open(os.path.join(OUT, name + ".wav"), "wb") as out:
        out.setnchannels(1 if sound.ndim == 1 else sound.shape[1])
        out.setsampwidth(2)
        out.setframerate(rate)
        out.writeframes((np.clip(sound, -1, 1) * 32767).astype("<i2").tobytes())
    print(f"{name:14} {len(sound) / rate:5.1f} s", flush=True)


def band(sound, low, high, rate):
    """Keeps a band of frequencies, with soft edges. The sound wraps around."""
    f = np.fft.rfftfreq(len(sound), 1 / rate)
    keep = 1 / (1 + (low / np.maximum(f, 1e-3)) ** 4) / (1 + (f / high) ** 4)
    return np.fft.irfft(np.fft.rfft(sound) * keep, len(sound))


def stadium_echo(rate, seconds=2.0):
    """What the bowl answers: left and right differ, high tones die first."""
    t = np.arange(int(seconds * rate)) / rate
    sides = []
    for _ in range(2):
        tail = sum(band(rng.standard_normal(len(t)), low, high, rate) * np.exp(-6.9 * t / lasts) * gain
                   for low, high, lasts, gain in ((120, 500, 1.6, 0.7), (500, 1800, 1.5, 1.0), (1800, 3600, 0.7, 0.35)))
        sides.append(tail * np.clip((t - 0.03) / 0.05, 0, 1))
    echo = np.stack(sides, 1)
    return echo / np.sqrt((echo ** 2).sum() / 2)


def wrapped_echo(sound, echo, wet):
    """Adds the bowl's answer to a loop."""
    n = len(sound)
    padded = np.zeros((n, 2))
    padded[:min(n, len(echo))] = echo[:n]
    answer = np.fft.irfft(np.fft.rfft(sound, axis=0) * np.fft.rfft(padded, axis=0), n, axis=0)
    return sound * (1 - wet) + answer * wet


# ---------------------------------------------------------------------------------------------
# On the pitch
# ---------------------------------------------------------------------------------------------

def clock(seconds):
    return np.arange(int(seconds * PITCH_RATE)) / PITCH_RATE


def hiss(t, low, high):
    return band(rng.standard_normal(len(t)), low, high, PITCH_RATE)


def thud(t, start, end, lasts):
    """A low note that drops as the ball springs back into shape."""
    pitch = end + (start - end) * np.exp(-t / 0.022)
    return np.sin(2 * np.pi * np.cumsum(pitch) / PITCH_RATE) * np.exp(-t / lasts) * np.minimum(1, t / 0.0012)


def ring(t, tones):
    """Tones as (Hz, gain, seconds to die away)."""
    return sum(gain * np.sin(2 * np.pi * hz * rng.uniform(0.97, 1.03) * t) * np.exp(-t / lasts) for hz, gain, lasts in tones) * np.minimum(1, t / 0.0006)


def outdoors(dry, amount=0.05):
    """The faint answer of the stands. The last moments fade so that nothing is cut off."""
    n = len(dry)
    echo = stadium_echo(PITCH_RATE, 1.2).mean(axis=1)
    answer = np.fft.irfft(np.fft.rfft(dry, 2 * n) * np.fft.rfft(echo, 2 * n), 2 * n)[:n]
    return (dry + answer * amount) * np.minimum(1, (n - np.arange(n)) / (0.15 * PITCH_RATE))


def kick(hard):
    """hard 0..1: more slap and a deeper blow. The ball's air space rings near 1 kHz."""
    t = clock(0.7)
    blow = thud(t, 150 + 60 * hard, 62 + 12 * rng.random(), 0.035 + 0.02 * hard)
    ball = ring(t, ((255, 0.55, 0.028), (420, 0.42, 0.02), (690, 0.28, 0.014), (1030, 0.16 + 0.16 * hard, 0.011)))
    slap = hiss(t, 700, 2600 + 3400 * hard) * np.exp(-t / (0.004 + 0.003 * hard))
    turf = hiss(t, 2500, 7000) * np.exp(-t / 0.035)
    return outdoors(blow + ball + slap * (0.5 + 1.1 * hard) + turf * 0.03)


def bounce():
    t = clock(0.6)
    return outdoors(thud(t, 125, 58, 0.04) + ring(t, ((230, 0.3, 0.03), (390, 0.16, 0.02), (1030, 0.05, 0.012)))
                    + hiss(t, 300, 1700) * np.exp(-t / 0.007) * 0.35 + hiss(t, 1500, 5000) * np.exp(-t / 0.04) * 0.04)


def header():
    t = clock(0.5)
    return outdoors(thud(t, 230, 120, 0.028) + ring(t, ((340, 0.35, 0.022), (560, 0.18, 0.014), (1030, 0.08, 0.01)))
                    + hiss(t, 500, 1900) * np.exp(-t / 0.004) * 0.4)


def glove():
    t = clock(0.5)
    return outdoors(thud(t, 170, 85, 0.03) * 0.7 + hiss(t, 450, 3200) * np.exp(-t / 0.011) * 1.1 + hiss(t, 1200, 6000) * np.exp(-t / 0.05) * 0.06)


def body():
    t = clock(0.5)
    return outdoors(thud(t, 140, 72, 0.045) + hiss(t, 200, 900) * np.exp(-t / 0.016) * 0.6)


def post():
    t = clock(1.6)
    pipe = ring(t, ((214, 0.55, 0.30), (487, 0.5, 0.34), (902, 0.42, 0.26), (1466, 0.3, 0.17), (2150, 0.2, 0.1), (3040, 0.13, 0.06), (4310, 0.07, 0.03)))
    return outdoors(pipe + thud(t, 180, 80, 0.035) * 0.8 + hiss(t, 900, 5000) * np.exp(-t / 0.004) * 0.7, 0.1)


def net():
    t = clock(0.9)
    flutter = 1 + 0.5 * np.sin(2 * np.pi * (24 - 9 * t) * t + rng.random() * 6)
    cords = hiss(t, 1500, 7500) * np.minimum(1, t / 0.012) * np.exp(-t / 0.13) * flutter
    return outdoors(cords + thud(t, 90, 60, 0.05) * 0.35 + hiss(t, 400, 1500) * np.exp(-t / 0.09) * 0.3)


def board():
    t = clock(0.9)
    rattle = np.interp(t, np.arange(0, 1, 0.021), rng.random(48) ** 3) * np.exp(-t / 0.12)
    return outdoors(ring(t, ((92, 0.8, 0.09), (163, 0.6, 0.07), (248, 0.4, 0.06), (395, 0.25, 0.04)))
                    + hiss(t, 400, 2600) * np.exp(-t / 0.008) * 0.6 + hiss(t, 900, 4000) * rattle * 0.12, 0.09)


def scrape(seconds, low, high):
    """Studs and cloth over grass: uneven, because the turf is."""
    t = clock(seconds)
    grain = np.interp(t, np.arange(0, seconds + 0.1, 0.011), 0.35 + 0.65 * rng.random(int((seconds + 0.1) / 0.011) + 1))
    return hiss(t, low, high) * grain * np.minimum(1, t / 0.02) * np.minimum(1, (seconds - t) / (0.75 * seconds)) ** 1.6


def tackle():
    sound = scrape(0.7, 900, 5200) * 0.45
    hit = kick(0.5)[:len(sound)]
    sound[:len(hit)] += hit
    return sound


def whistle(blasts):
    """A pea whistle: two close notes chopped by the pea. Blasts as (start, seconds)."""
    t = clock(blasts[-1][0] + blasts[-1][1] + 0.9)
    sound = np.zeros(len(t))
    for start, lasts in blasts:
        s = t - start
        on = np.clip(s / 0.018, 0, 1) * np.clip((lasts - s) / 0.05, 0, 1)
        pea = np.sin(2 * np.pi * 37 * s + 0.7 * np.sin(2 * np.pi * 5.3 * s))
        strain = 1 - 0.05 * np.exp(-np.maximum(s, 0) / 0.03) - 0.02 * np.clip((s - lasts + 0.08) / 0.08, 0, 1)
        phase = 2 * np.pi * np.cumsum((2980 + 55 * pea) * strain) / PITCH_RATE
        tone = np.sin(phase) + 0.55 * np.sin(phase * 1.083 + 1) + 0.12 * np.sin(2 * phase) + 0.05 * np.sin(3 * phase)
        sound += on * (0.62 + 0.38 * pea) * (tone + hiss(t, 2200, 5200) * 0.35)
    return outdoors(sound, 0.16)


# ---------------------------------------------------------------------------------------------
# In the stands
# ---------------------------------------------------------------------------------------------

def smooth_steps(times, values, n, rate, glide):
    """Values that hold from each time on, with a glide between them."""
    steps = values[np.clip(np.searchsorted(times, np.arange(n) / rate, side="right") - 1, 0, len(values) - 1)]
    width = max(1, int(glide * rate))
    padded = np.concatenate((np.full(width, steps[0]), steps, np.full(width, steps[-1])))
    total = np.cumsum(padded)
    return ((total[width:] - total[:-width]) / width)[width // 2:width // 2 + n]


def voice(pitch, loud, mouth, strain, breath, consonants=(), rate=CROWD_RATE):
    """One throat. Per sample: pitch in Hz and loudness; mouth as (times, vowels). strain 0..1 makes it a shout.
    consonants are (time, seconds, loudness)."""
    n = len(pitch)
    drift = band(rng.standard_normal(n // 256 + 1), 0.3, 7, rate / 256)
    pitch = pitch * (1 + 0.022 * np.interp(np.arange(n) / 256, np.arange(len(drift)), drift / drift.std()))
    phase = np.cumsum(pitch / rate) + rng.random()
    cords = 1 - 2 * (phase % 1)
    if strain > 0.5:
        cords = cords * (1 + 0.5 * strain * np.sin(np.pi * phase + 1))  # a hoarse shout wavers from beat to beat
    cords = cords + breath * rng.standard_normal(n)
    size, hop = 1024, 256
    window = np.sin(np.pi * (np.arange(size) + 0.5) / size)
    frames = n // hop
    wrapped = np.concatenate((cords * loud, np.zeros(size)))
    wrapped[n:] = wrapped[:size]
    at = np.arange(size) + hop * np.arange(frames)[:, None]
    spectrum = np.fft.rfft(wrapped[at] * window, axis=1)
    f = np.fft.rfftfreq(size, 1 / rate)
    shape = np.ones((frames, len(f)))
    throat = rng.uniform(0.92, 1.16)
    for formant in range(4):
        centres = np.array([VOWELS[v][formant] for v in mouth[1]]) * throat
        centre = smooth_steps(mouth[0], centres, frames, rate / hop, 0.05)[:, None]
        width = 110 + 0.09 * centre
        shape *= centre ** 2 / np.sqrt((centre ** 2 - f ** 2) ** 2 + (f * width) ** 2)
    shape *= (1 + (f / 500) ** 2) ** (0.05 + 0.3 * strain) / (1 + (f / 3200) ** 4)
    pieces = np.fft.irfft(spectrum * shape, size, axis=1) * window
    out = np.zeros(n + size)
    for start in range(4):  # frames four apart do not overlap
        rows = pieces[start::4]
        flat = rows.reshape(-1)
        out[start * hop:start * hop + len(flat)] += flat
    out[:size] += out[n:]
    out = out[:n]
    out = out / (np.sqrt((out ** 2).mean()) + 1e-9) * np.sqrt((loud ** 2).mean())
    for at, long, level in consonants:
        length = int(long * rate)
        low = rng.uniform(1400, 4200)
        burst = band(rng.standard_normal(length + 64), low, low * 1.8, rate)[:length]
        burst *= np.minimum(1, np.arange(length) / (0.15 * length)) * np.exp(-np.arange(length) / (0.45 * length)) * level / (burst.std() + 1e-9)
        out[np.arange(int(at * rate), int(at * rate) + length) % n] += burst
    return out


def crowd(count, seconds, sing, wet, copies=3, spread=0.55):
    """Adds up people. sing(n) gives one of them as arguments for voice(). Copies elsewhere in the stand, shifted, thicken it."""
    n = int(seconds * CROWD_RATE) // 256 * 256
    sound = np.zeros((n, 2))
    for _ in range(count):
        one = voice(*sing(n)) * np.exp(rng.normal(0, spread))
        pan = rng.uniform(0.08, 0.92)
        sound += one[:, None] * np.sqrt((1 - pan, pan))
    return thicken(sound, copies, wet)


def thicken(sound, copies, wet):
    total = sound.copy()
    for copy in range(1, copies):
        shifted = np.roll(sound, int(rng.uniform(0.06, 0.12) * copy * CROWD_RATE) if wet < 0 else rng.integers(len(sound)), axis=0)
        total += (shifted[:, ::-1] if copy % 2 else shifted) * 0.8
    return wrapped_echo(total, stadium_echo(CROWD_RATE), abs(wet))


def register():
    """A comfortable pitch: mostly men, some women and children."""
    return rng.uniform(105, 165) if rng.random() < 0.72 else rng.uniform(190, 270)


def chatter(excited):
    """People talking, or calling out when excited."""
    def talk(n):
        seconds = n / CROWD_RATE
        times, vowels, tones, louds, consonants = [0.0], ["uh"], [1.0], [0.0], []
        t = rng.uniform(0, 1.5)
        while t < seconds - 0.6:
            words = rng.integers(2, 5) if excited else rng.integers(4, 14)
            level = rng.uniform(0.6, 1.0)
            for word in range(words):
                long = rng.uniform(0.16, 0.5) if excited else rng.uniform(0.09, 0.2)
                if t + long > seconds - 0.4:
                    break
                if rng.random() < 0.75:
                    consonants.append((max(0, t - 0.03), rng.uniform(0.025, 0.09), level * rng.uniform(0.1, 0.4)))
                times += [t, t + long * 0.8]
                vowels += [str(rng.choice(list(VOWELS)))] * 2
                tones += [(1.12 - 0.25 * word / words) * rng.uniform(0.92, 1.1)] * 2
                louds += [level, level * 0.08]
                t += long
            louds[-1] = 0.0
            t += rng.exponential(1.6 if excited else 0.7) + 0.15
        times = np.array(times)
        pitch = register() * (1.75 if excited else 1.2) * smooth_steps(times, np.array(tones), n, CROWD_RATE, 0.07)
        return pitch, smooth_steps(times, np.array(louds), n, CROWD_RATE, 0.045), (times, vowels), 0.7 if excited else 0.1, 0.3, consonants
    return talk


def shout(vowels, start, rise, fall, lasts, spread, strain):
    """Everybody at once: pitch goes start -> rise -> fall (times their own) over about so many seconds."""
    def one(n):
        t = np.arange(n) / CROWD_RATE
        begin = 0.02 + rng.exponential(spread)
        long = lasts * rng.uniform(0.65, 1.25)
        s = np.clip((t - begin) / long, 0, 1)
        pitch = register() * np.interp(s, (0, 0.2, 1), (start, rise, fall)) * rng.uniform(0.92, 1.1)
        loud = np.clip((t - begin) / 0.06, 0, 1) * np.clip((1 - s) / 0.55, 0, 1) ** 1.3
        turns = begin + long * np.linspace(0, 0.6, len(vowels))
        return pitch, loud, (turns, vowels), strain, 0.35, [(max(0, begin - 0.03), 0.05, 0.3)]
    return one


def jubilation(n):
    """A goal: shouts one after another, each a little lower and shorter of breath."""
    t = np.arange(n) / CROWD_RATE
    pitch, loud = np.full(n, 200.0), np.zeros(n)
    own, begin, times, vowels = register() * rng.uniform(1.9, 2.5), 0.02 + rng.exponential(0.16), [0.0], ["a"]
    while begin < 7.5:
        long = rng.uniform(0.6, 2.4)
        inside = (t >= begin) & (t < begin + long)
        s = (t[inside] - begin) / long
        tired = 1 - 0.07 * begin
        pitch[inside] = own * tired * np.interp(s, (0, 0.15, 0.7, 1), (0.85, 1.08, 1.0, 0.8))
        loud[inside] = np.clip(s * long / 0.07, 0, 1) * np.clip((1 - s) * long / 0.2, 0, 1) * max(0.12, 1.05 - 0.11 * begin) * rng.uniform(0.7, 1)
        times += [begin, begin + long * 0.5]
        vowels += [str(rng.choice(["e", "a", "a", "uh"])), str(rng.choice(["a", "e", "o"]))]
        begin += long + rng.uniform(0.05, 0.35)
    return pitch, loud, (np.array(times), vowels), 0.65, 0.12


def choir(notes, beat, loop_beats):
    """A song as (beat, length in beats, semitones above A), half sung and half shouted. People slide into the notes,
    are neither in time nor in tune, run out of breath and leave a line out."""
    def one(n):
        late, off = rng.normal(0.01, 0.045), rng.normal(0, 0.25)
        octave = 1 if rng.random() < 0.75 else 2
        t = np.arange(n) / CROWD_RATE
        pitch, loud, consonants, begins = np.full(n, 110.0 * octave), np.zeros(n), [], []
        silent = {int(line) for line in range(loop_beats // 8) if rng.random() < 0.18}
        for at, long, tone in notes:
            begin = at * beat + late + rng.normal(0, 0.028)
            begins.append(begin)
            s = (t - begin) % (loop_beats * beat)
            lasts = long * beat * rng.uniform(0.62, 0.88)
            inside = s < lasts + 0.12
            own = 110 * octave * 2 ** ((tone + off + rng.normal(0, 0.18)) / 12)
            pitch[inside] = own * np.interp(s[inside] / lasts, (0, 0.18, 0.7, 1.1), (0.9, 1.01, 1.0, 0.9))
            if int(at // 8) in silent:
                continue
            level = rng.uniform(0.7, 1.0)
            loud[inside] = level * (np.clip(s / 0.035, 0, 1) * np.interp(s / lasts, (0, 0.15, 0.8, 1.1), (1, 1, 0.65, 0)))[inside]
            consonants.append((max(0.0, begin - 0.035), rng.uniform(0.03, 0.08), level * rng.uniform(0.15, 0.4)))
        order = np.argsort(begins)
        vowels = [str(rng.choice(["o", "a", "e", "uh"])) for _ in notes]
        return pitch, loud, (np.array(begins)[order], [vowels[i] for i in order]), 0.6, 0.3, consonants
    return one


def claps(n, times, people, slack):
    """Hands, one short burst each, from everywhere in the stand, with the edge taken off by the distance."""
    sound = np.zeros((n, 2))
    length = int(0.03 * CROWD_RATE)
    t = np.arange(length) / CROWD_RATE
    for _ in range(people):
        tone, pan, near = rng.uniform(800, 1800), rng.uniform(0.05, 0.95), np.exp(rng.normal(0, 0.8))
        for at in times(rng):
            burst = np.sin(2 * np.pi * tone * t + rng.random() * 6) * np.exp(-t / 0.004) + rng.standard_normal(length) * np.exp(-t / 0.0025) * 0.7
            first = int((at + rng.normal(0, slack)) * CROWD_RATE) % n
            np.add.at(sound, (np.arange(first, first + length) % n,), burst[:, None] * near * np.sqrt((1 - pan, pan)))
    return np.stack([band(side, 450, 2500, CROWD_RATE) for side in sound.T], 1)


def drum(n, times):
    t = np.arange(int(0.6 * CROWD_RATE)) / CROWD_RATE
    hit = np.sin(2 * np.pi * np.cumsum(58 + 45 * np.exp(-t / 0.03)) / CROWD_RATE) * np.exp(-t / 0.16)
    hit += band(rng.standard_normal(len(t)), 200, 1600, CROWD_RATE) * np.exp(-t / 0.012) * 0.8
    sound = np.zeros((n, 2))
    for at in times:
        first = int((at + rng.normal(0, 0.011)) * CROWD_RATE)
        np.add.at(sound, (np.arange(first, first + len(hit)) % n,), hit[:, None] * (0.8, 0.6) * rng.uniform(0.55, 1))
    return sound


def swell(n, depth, low, high):
    """Loudness that comes and goes like the talk in a stand, and wraps around."""
    wander = band(rng.standard_normal(n // 256), low, high, CROWD_RATE / 256)
    return np.exp(depth * np.interp(np.arange(n) / 256, np.arange(n // 256), wander / wander.std(), period=n // 256))[:, None]


def babble(seconds, excited):
    """The stand as heard from the pitch: a soft body of voices that ebbs and flows, now one block louder and now another."""
    blocks = [crowd(16, seconds, chatter(excited), 0.25, 2, 0.9) for _ in range(4)]
    n = len(blocks[0])
    return sum(level(block) * swell(n, 0.75, 0.06, 0.5) for block in blocks) * swell(n, 0.35, 0.04, 0.2)


def caller(vowels, start, rise, fall, lasts, friends):
    """One loud person somewhere in the stand, with or without friends."""
    alone = crowd(1 + friends, lasts + 1.6, shout(vowels, start, rise, fall, lasts, 0.12, 0.6), -0.35, 1, 0.3)
    return fade_out(alone, 0.6)


def level(sound):
    return sound / np.sqrt((sound ** 2).mean())


def fade_out(sound, seconds):
    n = int(seconds * CROWD_RATE)
    sound[-n:] *= (np.linspace(1, 0, n) ** 1.5)[:, None]
    return sound


def tune_of(notes, bpm, beats, drums, hands):
    """A supporters' song with a drum and clapping, exactly as long as its loop."""
    n = int(beats * 60 / bpm * CROWD_RATE) // 256 * 256
    beat = n / CROWD_RATE / beats
    people = crowd(70, n / CROWD_RATE, choir(notes, beat, beats), -0.3, 3, 0.7)
    clapping = claps(n, lambda r: [b * beat for b in hands if r.random() < 0.8], 300, 0.04)
    return level(people) + 0.2 * level(wrapped_echo(clapping, stadium_echo(CROWD_RATE), 0.4)) + 0.2 * level(wrapped_echo(drum(n, [b * beat for b in drums]), stadium_echo(CROWD_RATE), 0.2))


def make_pitch():
    for i in range(3):
        save(f"S_KickHard{i}", kick(0.85 + 0.08 * i), PITCH_RATE, 0.95)
        save(f"S_Kick{i}", kick(0.35 + 0.1 * i), PITCH_RATE, 0.9)
        save(f"S_Touch{i}", kick(0.04 + 0.05 * i), PITCH_RATE, 0.85)
        save(f"S_Bounce{i}", bounce(), PITCH_RATE, 0.9)
    for i in range(2):
        save(f"S_Header{i}", header(), PITCH_RATE, 0.9)
        save(f"S_Glove{i}", glove(), PITCH_RATE, 0.9)
        save(f"S_Body{i}", body(), PITCH_RATE, 0.9)
        save(f"S_Net{i}", net(), PITCH_RATE, 0.9)
        save(f"S_Tackle{i}", tackle(), PITCH_RATE, 0.9)
        save(f"S_Slide{i}", scrape(0.85, 700, 4600), PITCH_RATE, 0.8)
    save("S_Post0", post(), PITCH_RATE, 0.95)
    save("S_Board0", board(), PITCH_RATE, 0.9)
    save("S_WhistleShort", whistle([(0, 0.32)]), PITCH_RATE, 0.8)
    save("S_WhistleLong", whistle([(0, 0.85)]), PITCH_RATE, 0.8)
    save("S_WhistleEnd", whistle([(0, 0.4), (0.62, 0.4), (1.24, 1.3)]), PITCH_RATE, 0.8)


def goal():
    n = int(10 * CROWD_RATE) // 256 * 256
    cheer = level(crowd(26, 10, jubilation, -0.2, 1, 0.7)) + 0.6 * level(crowd(60, 10, jubilation, -0.35, 2, 0.8))
    hands = claps(n, lambda r: np.arange(r.uniform(0.6, 2), 9, 1 / r.uniform(3.2, 4.6)), 40, 0.02)
    return fade_out(cheer + 0.15 * level(hands), 3.5)


def together(count, seconds, vowels, start, rise, fall, lasts, spread, strain, wet, fade):
    return fade_out(crowd(count, seconds, shout(vowels, start, rise, fall, lasts, spread, strain), -wet, 2, 0.8), fade)


def applause():
    n = int(6 * CROWD_RATE)
    hands = claps(n, lambda r: np.arange(r.exponential(0.35), min(5.6, r.uniform(2.5, 7)), 1 / r.uniform(2.8, 5)), 170, 0.03)
    return fade_out(wrapped_echo(hands, stadium_echo(CROWD_RATE), 0.12), 2.5)


def clapped_rhythm():
    n = int(3.4 * CROWD_RATE)
    hands = claps(n, lambda _: [0.1, 0.5, 0.9, 1.1, 1.3, 1.7, 1.9, 2.1, 2.3, 2.7, 2.9], 26, 0.018)
    return fade_out(wrapped_echo(hands, stadium_echo(CROWD_RATE), 0.2), 0.5)


# Two tunes of our own, one for each end.
RISING = [(0, 1, 0), (1, 1, 3), (2, 2, 7), (4, 1, 5), (5, 1, 3), (6, 2, 5), (8, 1, 0), (9, 1, 3), (10, 2, 7), (12, 1.5, 10), (13.5, 0.5, 8), (14, 2, 7),
          (16, 1, 8), (17, 1, 7), (18, 2, 5), (20, 1, 7), (21, 1, 5), (22, 2, 3), (24, 1, 5), (25, 1, 3), (26, 1, 2), (27, 1, -2), (28, 3, 0)]
MARCHING = [(0, 0.75, 4), (1, 0.75, 4), (2, 1.5, 7), (4, 0.75, 4), (5, 0.75, 4), (6, 1.5, 2), (8, 0.75, 4), (9, 0.75, 4), (10, 1, 7), (11, 1, 9), (12, 2.5, 7),
            (16, 0.75, 9), (17, 0.75, 9), (18, 1.5, 12), (20, 0.75, 7), (21, 0.75, 7), (22, 1.5, 4), (24, 1, 5), (25, 1, 4), (26, 1, 2), (27, 1, -1), (28, 2.5, 0)]
PATTERN = [0, 1, 2, 2.5, 3, 4.5, 5.5, 6]

# How loud on average, and how it is made. The calls are heard on their own now and then.
STANDS = {
    "S_Murmur": (0.13, lambda: babble(34, False)),
    "S_Buzz": (0.14, lambda: babble(22, True)),
    "S_Goal": (0.2, goal),
    "S_Ooh": (0.19, lambda: together(70, 3.4, ["o", "u", "u"], 1.5, 1.95, 1.15, 1.7, 0.1, 0.55, 0.3, 1)),
    "S_Groan": (0.18, lambda: together(60, 3.4, ["a", "o", "o"], 1.55, 1.45, 0.85, 1.6, 0.16, 0.4, 0.3, 1)),
    "S_Boo": (0.15, lambda: together(60, 4.4, ["u", "u", "o"], 1.15, 1.3, 1.1, 3.0, 0.4, 0.5, 0.3, 1.2)),
    "S_Applause": (0.09, applause),
    "S_SongCoral": (0.12, lambda: tune_of(RISING, 116, 32, [*range(0, 32, 2), 15.5, 31.5], range(1, 32, 2))),
    "S_SongSky": (0.12, lambda: tune_of(MARCHING, 126, 32, range(0, 32, 2), [8 * bar + b for bar in range(4) for b in PATTERN])),
    "S_Call0": (0.1, lambda: caller(["uh", "o"], 1.7, 2.1, 1.3, 0.7, 2)),
    "S_Call1": (0.1, lambda: caller(["e", "i"], 1.9, 2.3, 1.7, 0.45, 1)),
    "S_Call2": (0.1, lambda: caller(["a", "uh"], 1.5, 1.9, 1.2, 0.9, 7)),
    "S_Call3": (0.1, lambda: caller(["o", "e"], 1.6, 2.2, 1.5, 0.6, 4)),
    "S_Call4": (0.08, clapped_rhythm),
}


def make_stand(name):
    global rng
    rng = np.random.default_rng(zlib.crc32(name.encode()))
    loud, make = STANDS[name]
    save(name, make(), CROWD_RATE, rms=loud)


if __name__ == "__main__":
    os.makedirs(OUT, exist_ok=True)
    asked = sys.argv[1:]
    if not asked or "pitch" in asked:
        make_pitch()
    wanted = [name for name in STANDS if not asked or name in asked or "crowd" in asked]
    with ProcessPoolExecutor(min(6, os.cpu_count())) as workers:
        list(workers.map(make_stand, wanted))
