#!/usr/bin/env python3
"""make_instruments.py - writes Warpline Pocket's 100 instrument patches into Content/Patches/<type>/.
They are SYNTHESISED (additive wavetables, one frame per register so body resonances stay put in Hz), not sampled.
Usage: python3 tools/make_instruments.py [project folder]. Needs numpy. Part of Warpline. GPLv3 (see LICENSE)."""
import base64, copy, json, math, os, sys
import numpy as np

ROOT = sys.argv[1] if len(sys.argv) > 1 else os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
T = json.load(open(os.path.join(ROOT, "tools", "instrument_template.json")))
NOTES = [24, 36, 48, 60, 72, 84, 96, 108]
RNG = np.random.default_rng(7)
PHASE = RNG.uniform(0, 2 * math.pi, 200)


def frame(src, formants, cut, note):
    """One 2048-sample cycle for the register around `note`."""
    f0 = 440.0 * 2 ** ((note - 69) / 12)
    n = max(1, min(128, int(15000 / f0)))
    h = np.arange(1, n + 1)
    f = h * f0
    if src[0] == "saw":            # (saw, slope)
        a = h ** -src[1]
    elif src[0] == "struck":       # (struck, slope, strike point)
        a = h ** -src[1] * (np.abs(np.sin(math.pi * h / src[2])) + 0.05)
    elif src[0] == "odd":          # (odd, slope, even level)
        a = h ** -src[1] * np.where(h % 2 == 1, 1.0, src[2])
    else:                          # (list, amplitudes)
        a = np.array([src[1][i] if i < len(src[1]) else 0.0 for i in range(n)])
    if formants:
        body = np.full(n, 0.25)
        for centre, gain, octaves in formants:
            body += gain * np.exp(-0.5 * (np.log2(f / centre) / octaves) ** 2)
        a = a * body
    a = a / np.sqrt(1 + (f / cut) ** 4)
    x = np.zeros(2048)
    t = np.arange(2048) / 2048 * 2 * math.pi
    for i in range(n):
        x += a[i] * np.sin(h[i] * t + (PHASE[i] if i else 0))
    return (x / max(1e-9, np.abs(x).max()) * 0.95).astype("<f4")


def table(base, name, src, formants, cut):
    w = copy.deepcopy(base)
    comp = w["groups"][0]["components"][0]
    comp["keyframes"] = [{"position": int(round(n * 256 / 127)),
                          "wave_data": base64.b64encode(frame(src, formants, cut, n).tobytes()).decode()} for n in NOTES]
    comp["interpolation_style"] = 1
    w["groups"][0]["components"] = [comp]
    w["name"] = name
    return w


def patch(name, style, p):
    d = copy.deepcopy(T)
    s = d["settings"]
    d.update(preset_name=name, preset_style=style, author="Warpline Pocket", comments="Synthesised instrument")
    mods = []

    def mod(source, dest, amount, bipolar=False):
        mods.append((source, dest))
        n = len(mods)
        s["modulations"][n - 1] = {"source": source, "destination": dest}
        s["modulation_%d_amount" % n] = amount
        s["modulation_%d_bipolar" % n] = 1.0 if bipolar else 0.0

    def env(i, a, dc, su, r):
        for k, v in (("attack", a), ("decay", dc), ("release", r)):
            s["env_%d_%s" % (i, k)] = max(0.0, v) ** 0.25      # the engine's times are value^4 seconds
        s["env_%d_sustain" % i] = su

    s.update(polyphony=6.0 if p.get("voices", 6) >= 6 else float(p["voices"]), velocity_track=p.get("vel", 0.55),
             volume=(73.0 + p.get("gain", 0.0)) ** 2, oversampling=0.0)
    wt = table(s["wavetables"][0], name, p["src"], p.get("formants"), p.get("cut", 9000))
    s["wavetables"][0] = wt
    s.update(osc_1_on=1.0, osc_1_level=0.72, osc_1_wave_frame=0.0, osc_1_unison_voices=float(p.get("unison", 1)),
             osc_1_unison_detune=p.get("detune", 2.2))
    mod("note", "osc_1_wave_frame", 1.0)
    if p.get("double"):            # a second, slightly detuned player or string
        s["wavetables"][1] = copy.deepcopy(wt)
        s.update(osc_2_on=1.0, osc_2_level=p["double"][1], osc_2_tune=p["double"][0], osc_2_wave_frame=0.0,
                 osc_2_transpose=float(p["double"][2]))
        mod("note", "osc_2_wave_frame", 1.0)
    else:
        s["osc_2_on"] = 0.0
    env(1, *p["env"])
    s.update(filter_1_on=1.0, filter_1_model=0.0, filter_1_cutoff=p.get("fc", 100.0), filter_1_resonance=0.1,
             filter_1_keytrack=0.5, filter_1_blend=0.0, filter_1_mix=1.0, osc_1_destination=0.0, osc_2_destination=0.0,
             sample_destination=0.0)
    mod("velocity", "filter_1_cutoff", p.get("velbright", 0.16))
    if "bright" in p:              # brightness envelope: (amount, attack, decay, sustain)
        amt, a, dc, su = p["bright"]
        env(2, a, dc, su, 0.3)
        mod("env_2", "filter_1_cutoff", amt)
    if "vib" in p:                 # (rate Hz, depth), comes in after the note starts
        rate, depth = p["vib"]
        s["lfos"][0] = {"name": "Sine", "num_points": 3, "points": [0.0, 1.0, 0.5, 0.0, 1.0, 1.0],
                        "powers": [0.0, 0.0, 0.0], "smooth": True}
        s.update(lfo_1_sync=0.0, lfo_1_frequency=math.log2(rate), lfo_1_delay_time=0.25, lfo_1_fade_time=0.7)
        mod("lfo_1", "osc_1_tune", depth, True)
        mod("mod_wheel", "osc_1_tune", 0.0)
    sample = s["sample"]
    noise = p.get("breath", 0.0)
    strike = p.get("strike", 0.0)
    if noise or strike:
        s.update(sample_on=1.0, sample_level=noise, sample_keytrack=0.0, sample_loop=1.0)
        if strike:                 # hammer, pluck or bow noise, gone in a few ms
            env(3, 0.0, 0.035, 0.0, 0.02)
            mod("env_3", "sample_level", strike)
    else:
        s["sample_on"] = 0.0
        sample["samples"] = base64.b64encode(bytes(1024)).decode()
        sample["length"] = 512
        sample.pop("samples_stereo", None)
    s.update(reverb_on=1.0 if p.get("rev", 0.18) else 0.0, reverb_dry_wet=p.get("rev", 0.18), reverb_size=p.get("room", 0.5),
             reverb_decay_time=0.2)
    s.update(chorus_on=1.0 if p.get("chorus") else 0.0, chorus_voices=2.0, chorus_dry_wet=p.get("chorus", 0.0))
    d.update(macro1="TONE", macro2="ATTACK", macro3="RELEASE", macro4="ROOM")
    mod("macro_control_1", "filter_1_cutoff", 0.25)
    mod("macro_control_2", "env_1_attack", 0.35)
    mod("macro_control_3", "env_1_release", 0.3)
    mod("macro_control_4", "reverb_dry_wet", 0.35)
    mod("aftertouch", "filter_1_cutoff", 0.12)
    return d


# ----- families --------------------------------------------------------------------------------
def V(base, **kw):
    q = dict(base)
    q.update(kw)
    return q


PIANO = dict(src=("struck", 1.15, 8), cut=4200, env=(0.0, 5.0, 0.0, 0.35), fc=92, bright=(0.22, 0.0, 1.6, 0.0),
             double=(0.025, 0.4, 0), strike=0.22, velbright=0.24, vel=0.75)
EP = dict(src=("list", [1, .12, .05, .22, .02, .03, .1]), cut=6000, env=(0.0, 3.5, 0.0, 0.3), fc=95,
          bright=(0.25, 0.0, 0.5, 0.0), velbright=0.3, vel=0.75, chorus=0.3)
HARPSI = dict(src=("struck", 0.55, 11), cut=9000, env=(0.0, 2.2, 0.0, 0.12), fc=112, vel=0.1, velbright=0.0, strike=0.18,
              formants=[(900, .6, .8), (2600, 1.0, .9)])
ORGAN = dict(src=("list", [1, .8, .6, .5, 0, .35, 0, .3]), env=(0.008, 0.1, 1.0, 0.08), fc=116, vel=0.05, velbright=0.0,
             chorus=0.35, rev=0.22)
MALLET = dict(src=("list", [1, 0, 0, .35, 0, 0, 0, 0, 0, .12]), env=(0.0, 2.0, 0.0, 1.2), fc=118, strike=0.15, rev=0.28)
PLUCK = dict(src=("struck", 1.1, 5), cut=5000, env=(0.0, 2.6, 0.0, 0.25), fc=88, bright=(0.3, 0.0, 0.45, 0.0), strike=0.2,
             formants=[(110, .9, .6), (230, .8, .6), (2200, .3, 1.0)], vel=0.65)
VIOLIN = dict(src=("saw", 1.0), env=(0.09, 0.6, 0.85, 0.22), fc=104, vib=(5.8, 0.075), breath=0.035, strike=0.08,
              bright=(0.12, 0.12, 0.8, 0.5), formants=[(290, .9, .35), (480, 1.0, .35), (750, .7, .35), (2800, 1.3, .55)], cut=7000)
FLUTE = dict(src=("list", [1, .42, .16, .07, .03, .015]), env=(0.06, 0.3, 0.9, 0.14), fc=108, vib=(5.2, 0.06), breath=0.12,
             strike=0.18, rev=0.24)
CLAR = dict(src=("odd", 1.25, 0.08), cut=3800, env=(0.04, 0.2, 0.92, 0.1), fc=100, vib=(4.8, 0.025), breath=0.04,
            formants=[(1500, .5, .8)])
REED = dict(src=("saw", 0.9), env=(0.035, 0.25, 0.9, 0.11), fc=102, vib=(5.4, 0.055), breath=0.05, cut=6000,
            bright=(0.18, 0.05, 0.6, 0.45))
BRASS = dict(src=("saw", 0.9), env=(0.05, 0.4, 0.88, 0.14), fc=84, bright=(0.32, 0.07, 0.55, 0.55), velbright=0.28,
             breath=0.015, vel=0.7)
CHOIR = dict(src=("saw", 1.2), env=(0.28, 0.5, 0.95, 0.55), fc=98, vib=(5.0, 0.055), breath=0.04, unison=3, detune=2.6,
             rev=0.34, room=0.7, voices=5)
ENS = dict(src=("saw", 1.0), env=(0.18, 0.8, 0.92, 0.6), fc=100, unison=2, detune=3.0, double=(0.07, 0.55, 0), rev=0.32,
           room=0.75, chorus=0.25, voices=6, cut=6500, formants=[(350, .8, .7), (900, .5, .7), (2600, .8, .7)])

F = lambda *a: [tuple(x) for x in a]
VIOLA = F((230, .9, .35), (380, 1.0, .35), (600, .7, .35), (2200, 1.1, .55))
CELLO = F((110, .9, .4), (250, 1.0, .4), (420, .8, .4), (1500, .8, .6))
BASS = F((65, 1.0, .5), (120, 1.0, .5), (260, .7, .5), (900, .5, .7))
TPT = F((1250, 1.3, .7), (2500, .7, .6))
TBN = F((520, 1.2, .7), (1500, .5, .8))
HORN = F((420, 1.4, .6), (900, .3, .6))
TUBA = F((230, 1.3, .7), (600, .4, .7))
SOP = F((900, 1.0, .5), (2200, .9, .5))
ALTO = F((700, 1.0, .5), (1600, .8, .5), (2900, .4, .4))
TENOR = F((500, 1.1, .5), (1200, .8, .5), (2500, .4, .4))
BARI = F((320, 1.1, .5), (850, .8, .5), (1900, .3, .5))
AH = F((730, 1.6, .25), (1100, 1.1, .25), (2450, .6, .25))
OO = F((320, 1.8, .3), (800, .7, .3), (2300, .2, .3))
EH = F((500, 1.5, .25), (1800, 1.0, .25), (2500, .6, .25))
EE = F((300, 1.5, .25), (2250, 1.1, .22), (3000, .6, .25))
OH = F((500, 1.7, .25), (900, 1.0, .25), (2400, .4, .25))

LIST = {
    ("KY", "Keys", "Keys"): [
        ("Concert Grand", PIANO), ("Mellow Grand", V(PIANO, cut=2800, fc=84, rev=0.24, velbright=0.18)), ("Studio Grand", V(PIANO, cut=5200, rev=0.12)), ("Upright Piano", V(PIANO, cut=3200, double=(0.06, 0.45, 0), rev=0.1, env=(0.0, 3.2, 0.0, 0.25))),
        ("Felt Upright", V(PIANO, cut=1700, fc=78, strike=0.1, velbright=0.14)), ("Bright Pop Piano", V(PIANO, src=("struck", 0.9, 9), cut=7000, fc=104)),
        ("Honky Tonk", V(PIANO, double=(0.18, 0.6, 0), cut=5000)), ("Tine Electric", EP), ("Soft Tine", V(EP, velbright=0.18, fc=80, chorus=0.2)),
        ("Reed Electric", V(EP, src=("odd", 1.4, 0.25), chorus=0.15)), ("French Harpsichord", HARPSI), ("Harpsichord 4 8", V(HARPSI, double=(0.03, 0.35, 12))),
        ("Lute Harpsichord", V(HARPSI, cut=3500, fc=95, strike=0.1)), ("Clavinet", V(HARPSI, src=("struck", 0.7, 6), env=(0.0, 1.1, 0.0, 0.06), vel=0.6, rev=0.06)),
        ("Drawbar Organ", ORGAN), ("Church Organ", V(ORGAN, src=("list", [1, .7, .2, .6, 0, .1, 0, .4]), double=(0.02, 0.4, -12), rev=0.4, room=0.85, chorus=0.1, env=(0.06, 0.1, 1.0, 0.5))),
        ("Chapel Flutes", V(ORGAN, src=("list", [1, .12, .2, .05]), rev=0.35, env=(0.04, 0.1, 1.0, 0.25))), ("Accordion", V(ORGAN, src=("saw", 1.0), cut=4500, double=(0.11, 0.55, 0), env=(0.03, 0.1, 1.0, 0.09), chorus=0.0, formants=F((1200, .8, .9)))),
        ("Harmonium", V(ORGAN, src=("odd", 0.9, 0.5), cut=3500, double=(0.05, 0.4, -12), env=(0.09, 0.2, 1.0, 0.2), chorus=0.0)),
    ],
    ("BL", "Bell", "Chromatic Percussion"): [
        ("Celesta", MALLET), ("Orchestral Glockenspiel", V(MALLET, src=("list", [1, 0, .08, 0, 0, .3, 0, 0, 0, 0, .15]), env=(0.0, 2.8, 0.0, 2.0))),
        ("Vibraphone", V(MALLET, src=("list", [1, 0, 0, .28]), env=(0.0, 4.0, 0.0, 1.6), strike=0.08, vib=(5.0, 0.012))),
        ("Marimba", V(MALLET, src=("list", [1, 0, 0, .45]), env=(0.0, 0.9, 0.0, 0.6), bright=(0.2, 0.0, 0.12, 0.0), fc=90)),
        ("Xylophone", V(MALLET, src=("list", [1, 0, .5, 0, 0, .25]), env=(0.0, 0.45, 0.0, 0.3), strike=0.25)),
        ("Wind Up Music Box", V(MALLET, src=("list", [1, .02, 0, 0, .2, 0, 0, .1]), double=(0.04, 0.3, 12), env=(0.0, 1.6, 0.0, 1.0))),
        ("Tubular Bells", V(MALLET, src=("list", [.5, 1, 0, .7, 0, .5, 0, 0, .35, 0, .2]), env=(0.0, 5.0, 0.0, 3.0), double=(0.09, 0.35, 0), rev=0.38)),
        ("Timpani", V(MALLET, src=("list", [1, .7, .5, .3, .2]), cut=900, fc=70, env=(0.0, 1.8, 0.0, 1.2), strike=0.3, gain=2.0)),
        ("Kalimba", V(MALLET, src=("list", [1, 0, 0, 0, 0, .25]), env=(0.0, 1.1, 0.0, 0.5), strike=0.2)),
    ],
    ("ST", "Strings", "Strings"): [
        ("Solo Violin", VIOLIN), ("Violin Espressivo", V(VIOLIN, vib=(6.0, 0.11), env=(0.14, 0.6, 0.9, 0.3))), ("Violin Spiccato", V(VIOLIN, env=(0.012, 0.22, 0.0, 0.14), strike=0.2)),
        ("Violin Section", V(VIOLIN, unison=3, double=(0.09, 0.5, 0), env=(0.16, 0.6, 0.9, 0.4), rev=0.28)),
        ("Solo Viola", V(VIOLIN, formants=VIOLA, vib=(5.4, 0.07), fc=98)), ("Viola Section", V(VIOLIN, formants=VIOLA, unison=3, double=(0.08, 0.5, 0), env=(0.18, 0.6, 0.9, 0.45), rev=0.28)),
        ("Solo Cello", V(VIOLIN, formants=CELLO, vib=(5.0, 0.07), fc=94, gain=1.0)), ("Cello Sul Tasto", V(VIOLIN, formants=CELLO, cut=2600, fc=82, env=(0.22, 0.8, 0.9, 0.4))),
        ("Cello Section", V(VIOLIN, formants=CELLO, unison=3, double=(0.07, 0.5, 0), env=(0.17, 0.6, 0.9, 0.45), fc=92, rev=0.28)),
        ("Contrabass", V(VIOLIN, formants=BASS, cut=3000, fc=84, vib=(4.6, 0.04), env=(0.12, 0.6, 0.85, 0.25), gain=1.5)),
        ("Bass Section", V(VIOLIN, formants=BASS, cut=2600, fc=80, unison=2, double=(0.05, 0.45, 0), env=(0.16, 0.6, 0.9, 0.35), gain=1.0)),
        ("Baroque Chamber Strings", V(ENS, unison=2, chorus=0.0)), ("Symphony Strings", ENS), ("Slow Strings", V(ENS, env=(0.7, 1.0, 0.95, 1.4), fc=92)),
        ("Orchestral Tremolo", V(ENS, vib=(9.0, 0.09), env=(0.1, 0.5, 0.95, 0.4))), ("Marcato Strings", V(ENS, env=(0.02, 0.7, 0.55, 0.3), bright=(0.25, 0.0, 0.4, 0.2), strike=0.12)),
    ],
    ("PL", "Pluck", "Guitar and Plucked"): [
        ("Nylon Guitar", PLUCK), ("Steel Guitar", V(PLUCK, src=("struck", 0.85, 7), cut=8000, fc=98, double=(0.03, 0.25, 0))),
        ("Twelve String", V(PLUCK, src=("struck", 0.85, 7), cut=8000, fc=100, double=(0.07, 0.5, 12))), ("Jazz Guitar", V(PLUCK, cut=2200, fc=78, formants=F((250, .8, .8), (900, .4, .8)), rev=0.12)),
        ("Concert Harp", V(PLUCK, src=("struck", 1.4, 2.6), env=(0.0, 4.0, 0.0, 1.4), strike=0.1, rev=0.3, formants=None)),
        ("Celtic Harp", V(PLUCK, src=("struck", 1.1, 3), env=(0.0, 2.8, 0.0, 1.0), rev=0.28)),
        ("Violin Pizzicato", V(PLUCK, formants=VIOLIN["formants"], env=(0.0, 0.35, 0.0, 0.25), rev=0.25)),
        ("Cello Pizzicato", V(PLUCK, formants=CELLO, env=(0.0, 0.7, 0.0, 0.35), rev=0.25, fc=80)),
        ("Upright Jazz Bass", V(PLUCK, formants=BASS, cut=1800, fc=72, env=(0.0, 2.0, 0.0, 0.18), rev=0.08, gain=2.0)),
        ("Sitar", V(PLUCK, src=("saw", 0.7), formants=F((1500, 1.2, .5), (3200, 1.0, .5)), double=(0.02, 0.2, 12), cut=8000, fc=104)),
        ("Banjo", V(PLUCK, src=("struck", 0.6, 9), cut=7500, fc=100, env=(0.0, 0.9, 0.0, 0.2), formants=F((500, .9, .5), (1500, .9, .5)))),
        ("Mandolin", V(PLUCK, src=("struck", 0.8, 6), cut=7500, fc=100, env=(0.0, 1.2, 0.0, 0.25), double=(0.08, 0.6, 0))),
        ("Koto", V(PLUCK, src=("struck", 0.9, 9), formants=F((600, .8, .7), (1900, .8, .7)), env=(0.0, 1.8, 0.0, 0.5))),
    ],
    ("LD", "Lead", "Woodwinds"): [
        ("Concert Flute", FLUTE), ("Breathy Flute", V(FLUTE, breath=0.24, fc=100)), ("Alto Flute", V(FLUTE, src=("list", [1, .55, .2, .08]), fc=94, breath=0.15)),
        ("Piccolo", V(FLUTE, src=("list", [1, .25, .08]), fc=120, vib=(5.8, 0.05), breath=0.07)), ("Pan Flute", V(FLUTE, src=("list", [1, .05, .2, 0, .06]), breath=0.2, strike=0.3, vib=(4.5, 0.04))),
        ("Recorder", V(FLUTE, src=("list", [1, .18, .25, .03, .05]), vib=(4.0, 0.015), breath=0.06)), ("Shakuhachi", V(FLUTE, breath=0.3, strike=0.35, vib=(4.6, 0.12), env=(0.12, 0.4, 0.85, 0.25))),
        ("Clarinet", CLAR), ("Bass Clarinet", V(CLAR, cut=2200, fc=88, formants=F((600, .7, .8)))),
        ("Oboe", V(REED, src=("saw", 0.7), formants=F((1100, 1.8, .4), (2800, 1.1, .4)))), ("English Horn", V(REED, src=("saw", 0.8), formants=F((900, 1.8, .4), (2000, .6, .4)), fc=94)),
        ("Bassoon", V(REED, formants=F((460, 1.8, .4), (1200, .8, .4)), fc=90, vib=(5.0, 0.035), gain=0.5)),
        ("Soprano Sax", V(REED, formants=SOP)), ("Alto Sax", V(REED, formants=ALTO, strike=0.12, breath=0.07)), ("Tenor Sax", V(REED, formants=TENOR, strike=0.14, breath=0.09, fc=98)),
        ("Baritone Sax", V(REED, formants=BARI, breath=0.08, fc=92)), ("Smoky Tenor", V(REED, formants=TENOR, breath=0.22, fc=86, vib=(4.8, 0.09), env=(0.09, 0.4, 0.85, 0.25))),
        ("Harmonica", V(REED, src=("odd", 0.8, 0.45), formants=F((1600, 1.2, .6)), double=(0.09, 0.35, 0), vib=(6.2, 0.07))),
        ("Clay Ocarina", V(FLUTE, src=("list", [1, .06, .09]), breath=0.05)),
    ],
    ("BR", "Brass", "Brass"): [
        ("Solo Trumpet", V(BRASS, formants=TPT, fc=90, vib=(5.5, 0.045))), ("Harmon Trumpet", V(BRASS, formants=F((1900, 2.2, .3), (3300, 1.2, .3)), fc=100, vib=(5.2, 0.03))),
        ("Flugelhorn", V(BRASS, formants=F((800, 1.2, .7)), cut=3200, vib=(5.0, 0.04), env=(0.07, 0.4, 0.9, 0.18))),
        ("Cornet", V(BRASS, formants=F((1000, 1.2, .7), (2000, .5, .6)), cut=5500, vib=(5.6, 0.06))),
        ("Trombone", V(BRASS, formants=TBN, fc=82, env=(0.07, 0.4, 0.9, 0.16))), ("French Horn", V(BRASS, formants=HORN, cut=2400, fc=78, env=(0.1, 0.6, 0.85, 0.35), rev=0.3)),
        ("Horn Ensemble", V(BRASS, formants=HORN, cut=2600, fc=80, unison=2, double=(0.08, 0.5, 0), env=(0.13, 0.6, 0.85, 0.45), rev=0.34)),
        ("Bass Trombone", V(BRASS, formants=F((350, 1.3, .7), (1100, .5, .8)), cut=2600, fc=78, gain=1.0)),
        ("Tuba", V(BRASS, formants=TUBA, cut=1800, fc=76, env=(0.07, 0.4, 0.9, 0.2), gain=1.5)),
        ("Symphonic Brass Section", V(BRASS, formants=TPT, unison=2, double=(0.08, 0.6, -12), rev=0.24)), ("Brass Stabs", V(BRASS, formants=TPT, unison=2, double=(0.07, 0.6, -12), env=(0.015, 0.35, 0.0, 0.14), bright=(0.4, 0.0, 0.25, 0.2))),
        ("Brass Swell", V(BRASS, formants=TBN, unison=2, double=(0.07, 0.55, 0), env=(0.55, 0.8, 0.95, 0.6), bright=(0.4, 0.9, 1.0, 0.8), rev=0.3)),
    ],
    ("VX", "Vocal", "Choir"): [
        ("Choir Aahs", V(CHOIR, formants=AH)), ("Choir Oohs", V(CHOIR, formants=OO)), ("Choir Ehs", V(CHOIR, formants=EH)),
        ("Boys Choir", V(CHOIR, formants=EE, fc=108, unison=2)), ("Male Choir", V(CHOIR, formants=OH, cut=3000, fc=86, double=(0.06, 0.4, -12))),
    ],
    ("PD", "Pad", "Orchestral"): [
        ("Orchestral Ensemble", V(ENS, double=(0.06, 0.55, -12), env=(0.12, 0.8, 0.92, 0.8))),
        ("Orchestra Tutti", V(ENS, double=(0.04, 0.6, 12), formants=F((300, .8, .8), (1200, .9, .7), (2800, .9, .7)), env=(0.04, 0.9, 0.85, 0.7), bright=(0.2, 0.02, 0.7, 0.4))),
        ("Orchestra Hit", V(ENS, double=(0.08, 0.7, -12), env=(0.0, 0.6, 0.0, 0.45), bright=(0.4, 0.0, 0.2, 0.0), strike=0.35)),
        ("Strings and Horns", V(ENS, double=(0.05, 0.55, -12), formants=HORN + F((2600, .5, .7)), env=(0.22, 0.9, 0.92, 1.0))),
        ("Winds Ensemble", V(ENS, src=("odd", 1.1, 0.35), formants=F((900, .9, .8), (2200, .6, .7)), env=(0.09, 0.6, 0.9, 0.4), chorus=0.15)),
        ("Cinematic Low Strings", V(ENS, formants=CELLO, double=(0.05, 0.6, -12), fc=82, cut=3200, env=(0.35, 1.0, 0.95, 1.2), gain=0.5)),
        ("High Strings Air", V(ENS, double=(0.05, 0.4, 12), cut=8500, fc=110, env=(0.45, 1.0, 0.95, 1.3), rev=0.42)),
    ],
}


def main():
    total = 0
    for (code, folder, style), entries in LIST.items():
        out = os.path.join(ROOT, "Content", "Patches", folder)
        os.makedirs(out, exist_ok=True)
        for name, params in entries:
            with open(os.path.join(out, "%s %s.vital" % (code, name)), "w") as f:
                json.dump(patch(name, style, params), f, separators=(",", ":"))
            total += 1
    print("make_instruments: %d patches" % total)


if __name__ == "__main__":
    main()
