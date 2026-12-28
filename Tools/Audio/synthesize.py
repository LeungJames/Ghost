"""Build the original combat foley. Run with Python 3, no packages required."""

from array import array
from math import cos, exp, sin, sqrt, tanh, tau
from pathlib import Path
from random import Random
import sys
import wave


RATE = 48000
MS = RATE // 1000
OUTPUT = Path(__file__).with_name("Waves")


class Sound:
    """Layer independent resonances, friction noise and pressure pulses. Times in ms."""

    def __init__(self, name, length):
        self.name = name
        self.samples = [0.] * (length * MS)
        self.rng = Random(name)

    def band(self, start, attack, decay, gain, low, high, q=.8):
        # Constant-peak bandpass with a moving resonance. Compensate for bandwidth
        # so sweeping a narrow filter downwards retains its weight.
        phase = tau * low / RATE
        step = (high / low) ** (1 / ((attack + 2 * decay) * MS))
        follow = exp(-1 / (MS * decay))
        amp = 1.
        x1 = x2 = y1 = y2 = 0.
        noise = self.rng.random
        offset = round(start * MS)
        rise = max(1, round(attack * MS))
        for i in range(min(len(self.samples) - offset, rise + round(6 * decay * MS))):
            alpha = sin(phase) / (2 * q)
            x = 2 * noise() - 1
            y = (alpha * (x - x2) + 2 * cos(phase) * y1 - (1 - alpha) * y2) / (1 + alpha)
            x2, x1 = x1, x
            y2, y1 = y1, y
            if i < rise:
                amp = (i / rise) ** 1.6
            else:
                amp *= follow
            self.samples[offset + i] += y * sqrt(3 * (1 + alpha) / alpha) * amp * gain
            if i < rise + 2 * decay * MS:
                phase *= step

    def pulse(self, start, decay, gain, hz, bend=0, drop=12, attack=.5):
        # Exponentially settling pitch models a struck, initially strained surface.
        offset = round(start * MS)
        for i in range(min(len(self.samples) - offset, round(decay * 7 * MS))):
            t = i / MS
            phase = tau * .001 * (hz * t + bend * drop * (1 - exp(-t / drop)))
            self.samples[offset + i] += gain * min(1, t / attack) * exp(-t / decay) * sin(phase)

    def edge(self, start, gain, scale=1.):
        # Inharmonic steel modes. Vary each excitation to avoid a single ringing note.
        for hz, amp, decay in [(1117, .27, 54), (1937, .32, 124), (2983, .25, 90),
                               (3021, .15, 110), (4493, .15, 69), (6321, .11, 41)]:
            self.pulse(start + self.rng.uniform(0, 3), decay, gain * amp,
                       hz * scale * self.rng.uniform(.988, 1.012), 55, 9)
        self.band(start, .45, 9, gain * .41, 7800, 2700)

    def body(self, start=0, weight=1.):
        self.pulse(start, 48 * weight, .98, 74 / weight, 187, 11, 1.3)
        self.pulse(start + 3, 24, .37, 156 / weight, 104, 20)
        self.band(start, .5, 28 * weight, .27, 485, 128)
        self.band(start + 2, 1, 11, .30, 2430, 410)
        self.band(start + 6, 2, 36 * weight, .11, 1150, 595)

    def swish(self, peak, duration, scale=1.):
        self.band(0, peak, duration, .37, 420 * scale, 121 * scale)
        self.band(peak * .4, peak * .6, duration * .68, .19, 1790 * scale, 320 * scale, 1.9)
        self.band(peak * .28, peak * .65, duration * .56, .14, 5140, 1390)
        self.band(peak * .8, peak * .22, duration * .4, .23, 910 * scale, 175 * scale, 4.)

    def write(self, peak, drive=1., *, output=OUTPUT, reflections=True):
        # Short early room reflections, soft saturation and DC rejection.
        out = []
        dc = 0.
        taps = [(19 * MS, .078), (32 * MS, -.055), (51 * MS, .041)] if reflections else []
        for i, dry in enumerate(self.samples):
            for delay, gain in taps:
                if i >= delay:
                    dry += self.samples[i - delay] * gain
            v = tanh(dry * drive)
            dc += .0025 * (v - dc)
            out.append((v - dc) * min(1, (len(self.samples) - i - 1) / (24 * MS)))
        scale = 32767 * peak / max(map(abs, out))
        pcm = array("h", (round(v * scale) for v in out))
        if sys.byteorder != "little":
            pcm.byteswap()
        with wave.open(str(output / f"S_{self.name}.wav"), "wb") as file:
            file.setparams((1, 2, RATE, 0, "NONE", ""))
            file.writeframes(pcm.tobytes())


def build():
    OUTPUT.mkdir(parents=True, exist_ok=True)
    s = Sound("Draw", 540)
    s.edge(0, .63)
    s.band(2, 22, 59, .21, 1630, 8700, 2.5)
    s.band(10, 52, 44, .16, 690, 2190, 4)
    s.edge(79, .29, 1.16)
    s.write(.43)

    s = Sound("Sheathe", 365)
    s.band(0, 33, 40, .19, 5640, 710, 1.6)
    s.pulse(94, 14, .56, 364, 119)
    s.edge(96, .43, .68)
    s.band(102, .5, 8, .22, 2130, 960)
    s.write(.32)

    for heavy in (False, True):
        suffix = "Heavy" if heavy else "Light"
        s = Sound("Swing" + suffix, 480 if heavy else 307)
        peak = 131 if heavy else 74
        s.swish(peak, 73 if heavy else 42, .74 if heavy else 1.13)
        s.band(0, peak * .76, 24, .11, 1130, 4850, 5)
        if heavy:
            s.pulse(113, 47, .43, 69, 120, 25, 23)
        s.write(.62 if heavy else .49, 1.2)

        s = Sound("Hit" + suffix, 615 if heavy else 483)
        s.body(2, 1.37 if heavy else .9)
        s.edge(0, .79 if heavy else .73, .76 if heavy else 1.08)
        s.band(4, 3, 30, .17, 7310, 930, 1.3)
        if heavy:
            s.band(28, 3, 23, .18, 1700, 271)
            s.pulse(24, 76, .42, 47, 33)
        s.write(.89 if heavy else .77, 1.32)

    s = Sound("Launch", 592)
    s.body(0, 1.17)
    s.edge(2, .77, .94)
    s.band(8, 29, 93, .34, 186, 1760, 2.5)
    s.band(24, 42, 65, .18, 1700, 7900, 3.6)
    s.write(.83)

    s = Sound("Rise", 469)
    s.band(0, 53, 81, .39, 169, 990, 1.7)
    s.band(9, 98, 64, .19, 865, 5890, 2.)
    s.write(.43)

    s = Sound("Dive", 540)
    s.swish(138, 97, .87)
    s.band(0, 215, 49, .25, 2580, 204, 3.)
    s.write(.54)

    s = Sound("Slam", 856)
    s.body(0, 1.44)
    s.edge(4, .62, .66)
    s.pulse(10, 152, .87, 44, 56, 45, 11)
    s.band(8, 9, 108, .33, 167, 68)
    s.band(1, 4, 65, .23, 5300, 814)
    for _ in range(24):
        t = s.rng.uniform(21, 317)
        s.band(t, .38, s.rng.uniform(4, 13), .25 * exp(-t / 125),
               s.rng.uniform(1600, 7100), 730, 1.72)
    s.write(.93, 1.29)

    s = Sound("Dodge", 359)
    s.swish(51, 51, .62)
    s.band(57, 27, 63, .21, 408, 1790, 1.43)
    s.write(.46)

    s = Sound("Jump", 325)
    s.pulse(1, 23, .32, 119, 120)
    s.band(0, 4, 20, .24, 1200, 310)
    s.band(14, 36, 57, .18, 209, 1160)
    s.write(.34)

    s = Sound("Land", 337)
    s.body(0, .86)
    s.pulse(34, 29, .5, 98, 132)
    s.band(37, 4, 41, .19, 1350, 441)
    s.write(.45)

    s = Sound("Punch", 270)
    s.band(0, 74, 36, .46, 525, 131)
    s.band(17, 45, 29, .17, 1410, 550)
    s.write(.41)

    s = Sound("PunchHit", 370)
    s.body(0, 1.06)
    s.band(0, .5, 15, .3, 3750, 940)
    s.pulse(8, 32, .24, 231, 130)
    s.write(.73, 1.55)


if __name__ == "__main__":
    build()
