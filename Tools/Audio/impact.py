"""Generate the 48 kHz impact stems with Python 3, then run Ghost.BuildImpactAudio."""

from math import exp, sin, tau
from pathlib import Path

from synthesize import MS, RATE, Sound


OUTPUT = Path(__file__).resolve().parents[2] / "Saved/GeneratedAudio"


def export(sound, peak, drive=1.):
    # Keep each stem dry. The room is driven once per swing, even on a cleave.
    sound.write(peak, drive, output=OUTPUT, reflections=False)


def contact(variation):
    ratio = .91 if variation == 1 else 1.08
    steel = Sound(f"ImpactMetal{variation:02}", 324)
    steel.edge(0, .98, ratio)
    steel.band(0, .12, 5, .52, 9500, 2620)
    steel.band(3, 3, 31, .13, 2870, 5800, 2.3)
    steel.pulse(1, 32, .48, 542 * ratio, 64, 6)
    steel.pulse(2, 53, .28, 837 / ratio, 33, 9)
    export(steel, .92, 1.63)

    bone = Sound(f"ImpactBone{variation:02}", 215)
    bone.band(0, .1, 8, .9, 3340, 1260, 1.5)
    bone.pulse(0, 9, .72, 610 * ratio, 576, 4, .14)
    # A dry fracture branches twice, then sheds several smaller cracks.
    for t in (6, 14, 18, 29, 37, 56):
        at = t * bone.rng.uniform(.92, 1.09)
        gain = .84 * exp(-t / 22)
        bone.band(at, .14, 4, gain, bone.rng.uniform(3150, 5880), 1190, 1.2)
        bone.pulse(at, 8, gain, bone.rng.uniform(489, 968), 210, 3)
    export(bone, .94, 1.95)

    flesh = Sound(f"ImpactFlesh{variation:02}", 270)
    flesh.band(0, .26, 13, .82, 1690, 520)
    flesh.band(1, .36, 15, .32, 5240, 793)
    flesh.pulse(0, 24, .95, 228 * ratio, 194, 5)
    # Separate short resonant liquid pops from the palm-like initial slap.
    for _ in range(21):
        t = flesh.rng.uniform(5, 99)
        gain = .42 * exp(-t / 42)
        f = flesh.rng.uniform(638, 2960)
        flesh.pulse(t, flesh.rng.uniform(2, 7), gain, f, -.55 * f, 4)
        flesh.band(t, .3, 5, gain, f * 1.5, 516)
    export(flesh, .93, 1.41)


def pressure(heavy):
    hz, decay = (66, 114) if heavy else (81, 68)
    s = Sound("ImpactSub" if heavy else "ImpactBody", 568 if heavy else 334)
    # A short pitch drop excites the air, then the fundamental stays in band.
    s.pulse(2, decay, 1., hz, 81, 6.1, 3.6)
    s.pulse(2, decay * .68, .23, 2 * hz, 162, 6.1, 2.)
    s.pulse(3, decay * .39, .14, 3 * hz, 243, 6.1, 1.)
    s.band(6, 4, decay * .61, .06, 301, 107, 1.6)
    export(s, .91, 1.24)


def room(large):
    s = Sound("ImpactVault" if large else "ImpactRoom", 1150 if large else 601)
    # Band-limited reflections arrive separately from the dry source.
    for t, gain in [(19, .58), (29, .39), (43, .31), (57, .26), (83, .14)]:
        s.band(t, 1., 8, gain, 1890, 212)
        s.pulse(t, 21, gain * .54, 193, 99, 5)
    # Orthogonal four-line diffusion with frequency-dependent losses.
    lines = [[0.] * n for n in (1153, 1481, 1879, 2333)]
    damp = [0.] * 4
    for i, x in enumerate(s.samples):
        for j, line in enumerate(lines):
            damp[j] += .46 * (line[i % len(line)] - damp[j])
        mean = sum(damp) * .5
        for j, line in enumerate(lines):
            line[i % len(line)] = x + (.82 if large else .65) * (mean - damp[j])
        s.samples[i] = .52 * x + .54 * (damp[0] + damp[1] - damp[2] + damp[3])
    export(s, .78, 1.46)


def execution():
    # Starts 460 ms before the authored killing frame, ends 120 ms before it.
    dive = Sound("ImpactDive", 340)
    phase = 0.
    for i in range(len(dive.samples)):
        t = i / len(dive.samples)
        phase += tau * (32 + 72 * (1 - t) ** 1.8) / RATE
        dive.samples[i] = min(1, i / (18 * MS)) * (sin(phase) + .29 * sin(phase * 2))
    dive.band(0, 32, 96, .14, 1530, 135, 1.5)
    export(dive, .86, 1.21)

    blast = Sound("ImpactRupture", 1360)
    blast.edge(0, .95, .78)
    blast.band(0, .13, 36, .44, 5910, 531)
    blast.band(1, .32, 65, .62, 996, 172)
    blast.pulse(1, 191, 1.5, 63, 139, 11, 1.7)
    blast.pulse(8, 122, .37, 126, 54, 17)
    for _ in range(52):
        t = blast.rng.uniform(7, 485)
        gain = .43 * exp(-t / 142)
        blast.band(t, .31, blast.rng.uniform(3, 14), gain, blast.rng.uniform(1950, 7680), 794)
        blast.pulse(t, 7, gain, blast.rng.uniform(312, 1680), 236, 4)
    blast.band(40, 24, 218, .18, 507, 131)
    blast.band(46, 36, 179, .1, 1963, 410)
    export(blast, .95, 1.32)


if __name__ == "__main__":
    OUTPUT.mkdir(parents=True, exist_ok=True)
    for variant in (1, 2):
        contact(variant)
    for strong in (False, True):
        pressure(strong)
        room(strong)
    execution()
