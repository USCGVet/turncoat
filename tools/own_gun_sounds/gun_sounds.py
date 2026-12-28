"""Gun sounds made from formulas alone: no recording goes in.

A shot is a pressure wave, a deep thump, the body of the boom, burning gas, the clicks of the bolt and a short tail. The longer the barrel, the
lower and longer all of it. Then the bullet leaves: a whiz of rushing air that falls and fades.

    python tools/own_gun_sounds/gun_sounds.py [folder]

writes wep_<gun>_fire.wav, _1, _2 and _3 for every gun, into assets/audio/own if no folder is named. Needs numpy and scipy. The seeds are fixed,
so a run can be repeated. Never build a long part from narrow bands of noise: each band hums its own note, like a sheet of metal.
"""
import sys
import wave
from pathlib import Path

import numpy as np
from scipy import signal

RATE = 48000
N = int(1.5 * RATE)
MS = np.arange(N) / RATE * 1000

# barrel in m, energy against a 5.56 rifle, whiz (first pitch in Hz, lowest pitch in Hz, falls within ms, fades within ms, dB more or less),
# length of the sound in s, whether the bolt moves by itself, and what the game calls the guns with this sound
GUNS = {
    "pistol":  dict(barrel=0.11, energy=0.4, whiz=(2400, 800, 130, 110, -4), secs=0.55, bolt=True, names=("m9",)),
    "carbine": dict(barrel=0.37, energy=1.0, whiz=(3800, 950, 210, 185, 0), secs=0.90, bolt=True, names=("g36c", "aks74u")),
    "assault": dict(barrel=0.46, energy=1.0, whiz=(3600, 900, 230, 200, 0), secs=0.95, bolt=True, names=("m4a1", "ak74m")),
    "medic":   dict(barrel=0.50, energy=1.0, whiz=(3500, 850, 235, 207, 0), secs=1.0, bolt=True, names=("m416",)),
    "support": dict(barrel=0.62, energy=1.1, whiz=(3300, 750, 245, 218, 0), secs=1.05, bolt=True, names=("m249", "pecheneg")),
    "sniper":  dict(barrel=0.70, energy=1.4, whiz=(3000, 600, 290, 250, 1), secs=1.15, bolt=False, names=("m40a5", "sv98")),
}
WHIZ_DB = -20.0

# The assault rifle. The other guns follow from it by their barrel
BLAST, BLAST_MS = 1.2717374576911877, 0.44059980772534213
THUMP, THUMP_FROM, THUMP_TO, THUMP_BEND_MS, THUMP_MS = 2.570449056288205, 287.2355998635239, 88.13248857543167, 9.496056977733094, 15.494591898043561
RING_DB = -10.581661969671934
GAS_DB = (-28.349939359263985, -27.669678824777634, -21.998967481186178, -22.72086346757883, -26.2271894561623, -29.142248991441917)
GAS_LOW_MS, GAS_HIGH_MS, HISS_DB, HISS_MS = 47.4486927794928, 35.97492347325489, -12.19334358944263, 107.86206761486956
CLICK_DB = (-5.792452942825378, -12.03301547052278, -14.602124765078523)
TAIL_LOW_DB, TAIL_MID_DB, TAIL_MS = -35.052501395085, -29.429055346412003, 142.8289259253333
DRIVE, HOLD = 1.0030502976543527, 0.30301212964767177
GAS_BANDS = ((90, 280), (280, 700), (700, 1700), (1700, 4200), (4200, 9000), (9000, 16000))
# short tones: Hz, dies away within ms, strength
RING = ((236, 26, 1.), (388, 22, .9), (571, 18, .9), (845, 15, .8), (1230, 12, .8), (1790, 9, .6), (2480, 7, .5))
CLICK = ((1460, 6, .5), (2310, 5, .8), (3270, 4.5, 1), (4480, 3.6, 1), (5930, 2.8, .9), (7650, 2, .8), (9800, 1.4, .6))
CLICK_MS = (23, 79, 92)


def db(v):
    return 10 ** (v / 20)


def band(x, lo, hi):
    return signal.sosfiltfilt(signal.butter(2, [lo, hi], "band", fs=RATE, output="sos"), x)


def low(x, hz):
    return signal.sosfiltfilt(signal.butter(2, hz, "low", fs=RATE, output="sos"), x)


def calm(rng, lo, hi):
    """Noise whose loudness hardly jumps about: gas roars, it does not crackle."""
    y = band(rng.standard_normal(N + 4000), lo, hi)
    for _ in range(4):
        loud = low(np.abs(signal.hilbert(y)), min(900, 0.6 * (hi - lo)))
        y = band(y / np.maximum(loud / loud.mean(), 0.15) ** 0.85, lo, hi)
    y = y[2000:2000 + N]
    return y / np.std(y)


def rush(rng, pitch, width, level):
    """Rushing air: one even stream of noise whose colour glides. pitch(ms) in Hz, width in octaves, level(ms)."""
    size, over = 512, 384
    f, sec, z = signal.stft(rng.standard_normal(N + 2 * size), RATE, nperseg=size, noverlap=over)
    at = np.maximum(sec * 1000 - 1000 * size / RATE, 0)
    mid = pitch(at)
    gain = np.exp(-0.5 * (np.log2(np.maximum(f, 20)[:, None] / mid) / width) ** 2) * level(at) / np.sqrt(mid * np.log(2) * width * np.sqrt(np.pi) / (RATE / 2))
    return signal.istft(z * gain, RATE, nperseg=size, noverlap=over)[1][size:size + N]


def tones(parts, at):
    """Short tones that die away, from the moment when at = 0."""
    u = np.maximum(at, 0)
    return np.where(at > 0, sum(v * np.sin(2 * np.pi * f * u / 1000) * np.exp(-u / d) for f, d, v in parts), 0) * (1 - np.exp(-u / 0.15))


def shot(gun, seed, vary=0.05):
    g, k = GUNS[gun], GUNS[gun]["barrel"] / 0.46
    octaves, deep, longer = np.log2(k), min(k ** -0.6 * g["energy"] ** -0.2, 1.9), k ** 0.8

    # what is left to chance
    rng = np.random.default_rng(seed)
    gas = [calm(rng, lo, hi) for lo, hi in GAS_BANDS]
    ring = [(f * rng.uniform(.98, 1.02), d, v * rng.choice((-1, 1))) for f, d, v in RING]
    click = [[(f * rng.uniform(.96, 1.04), d, v * rng.choice((-1, 1))) for f, d, v in CLICK] for _ in range(4)]

    def about(v, much=1.0):
        return v * (1 + vary * much * rng.uniform(-1, 1))

    # pressure wave and thump
    sweep = THUMP_TO * deep + (about(THUMP_FROM) - THUMP_TO) * deep * np.exp(-MS / (THUMP_BEND_MS * longer))
    wave_ms = BLAST_MS * k ** 0.35 * g["energy"] ** 0.33
    x = about(BLAST) * (1 - MS / about(wave_ms)) * np.exp(-MS / wave_ms) * (1 - np.exp(-MS / 0.03)) + about(THUMP) * np.sin(2 * np.pi * np.cumsum(sweep) / RATE) * np.exp(-MS / about(THUMP_MS * longer)) * (1 - np.exp(-MS / 0.8))

    # body of the boom: a short ring and air
    x += about(db(RING_DB)) * 0.75 * tones([(f * deep, d, v) for f, d, v in ring], MS)
    x += about(0.40) * rush(rng, lambda m: 720 * deep * (0.5 + 0.5 * np.exp(-m / 25)), 0.75, lambda m: np.exp(-m / (19 * longer)))
    x = np.tanh(DRIVE * x / 2) * 2 / DRIVE

    # burning gas. A longer barrel hisses less
    tilt = np.array(GAS_DB) + np.array([2, 2, 1, -4, -4, -4]) * octaves
    fast, slow = GAS_LOW_MS * k ** .5, GAS_HIGH_MS * k ** .5
    for i, y in enumerate(gas):
        fade = np.exp(-MS / about(fast + (slow - fast) * i / 5))
        x += db(tilt[i]) * 4 * y * ((fade + db(HISS_DB - 3) * np.exp(-MS / (HISS_MS * k ** .5))) if i > 2 else fade) * (1 - np.exp(-MS / (1.0 - 0.13 * i)))

    # the bolt
    if g["bolt"]:
        for i, (at, level) in enumerate(zip([about(ms, .6) for ms in CLICK_MS], CLICK_DB)):
            u = MS - at
            x += about(db(level), 2) * 1.2 * (tones(click[i], u) + np.where(u > 0, 0.5 * (gas[4] + gas[5]) * np.exp(-np.maximum(u, 0) / 2.2), 0))

    # a short tail
    tail_ms = TAIL_MS * .8 * longer
    x += 4 * (db(TAIL_LOW_DB + 4 * octaves) * 1.4 * rush(rng, lambda m: 170 * deep + 0 * m, 0.7, lambda m: np.exp(-m / tail_ms) * (1 - np.exp(-m / 22)))
              + db(TAIL_MID_DB) * rush(rng, lambda m: 900 * deep * (0.6 + 0.4 * np.exp(-m / 120)), 0.8, lambda m: np.exp(-m / tail_ms) * (1 - np.exp(-m / 22))))

    # a hand on the fader, slow enough not to rasp
    loud = low(np.abs(x), 60) + 0.35 * low(np.abs(x), 12)
    x = x / np.maximum(loud / loud.max(), 0.02) ** HOLD
    x = np.tanh(1.25 * x / np.abs(x).max()) / np.tanh(1.25)

    # and there goes the bullet
    first, lowest, glide, fades, more_db = g["whiz"]
    first, fades = about(first), about(fades)
    level = lambda m: (1 - np.exp(-np.maximum(m - 12, 0) / 22)) * np.exp(-(m - 100) / fades) / 0.98
    pitch = lambda m: np.maximum(first / (1 + m / glide), 0.6 * lowest)
    x = x + db(WHIZ_DB + more_db) * (0.9 * rush(rng, pitch, 0.33, level) + 0.45 * rush(rng, pitch, 0.95, level))

    x = x * np.clip((g["secs"] * 1000 - MS) / (300 * g["secs"]), 0, 1) ** 2
    return (x * (0.97 / np.abs(x).max()))[:int(g["secs"] * RATE)]


def save(path, x):
    with wave.open(str(path), "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes((np.clip(0.88 * x, -1, 1) * 32767).astype("<i2").tobytes())


if __name__ == "__main__":
    folder = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[2] / "assets/audio/own"
    folder.mkdir(parents=True, exist_ok=True)
    for gun, g in GUNS.items():
        for i in range(4):
            x = shot(gun, 100 + i)
            for name in g["names"]:
                save(folder / f"wep_{name}_fire{f'_{i}' if i else ''}.wav", x)
        print(gun, "->", ", ".join(g["names"]))
