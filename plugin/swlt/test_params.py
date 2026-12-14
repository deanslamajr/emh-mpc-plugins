#!/usr/bin/env python3
"""Offline test of the parameter names and flags of Super Wavetable LFO Turbo (plugin/swlt/param_names.py).

It checks params.json against the rule of param_names.py, and against facts that this file holds by itself: the names
and flags of the 120 controls, the 4 output names, a digest of the 513 old screen names, the 13 screen parameters of
the channel matrix (0.4.0), the 82 parameters that 0.4.3 removed, the defaults of the 16 Route pads, a digest of the 599
lines of params.lock as 0.4.3 fixed them, and one of all of it, and the 39 parameters of 0.5 stage 1 at indexes 599 to
637 with Trigger Mode (`retrig`) changed in place, the 20 screen keys of 0.5 stage 2 at 638 to 657, and the 22 parameters of 0.5 stage 3 (the LFO tab) at 658 to 679, and the 4 of 0.5.2 (Scan Seed) at 680 to 683. So an error in the rule does not pass because the same rule checks
it. It also has fail controls: wrong names, a removed key planted back, a wrong pad default, a lock that moves an
index, and two of the new keys swapped, must fail.

After a build it reads the built skin (build/skin), layout.conf and build/params.h too: no removed key is left, no label
of the page may be drawn from the name of a marked parameter, no Q-Link may sit on one or on MIDI Out, the Q-Links of
the Route sub-page are its 16 pads, MIDI Out is on Route only, and each Dest sub-page draws its wave bars in its own
destination's strip.

    test_params.py    (plugin/swlt/build.sh test runs it)
"""
import copy
import glob
import hashlib
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import param_names as pn  # noqa: E402

fails = 0


def check(what, ok, detail=""):
    global fails
    print("%s %s" % ("ok  " if ok else "FAIL", what))
    if not ok:
        fails += 1
        if detail:
            print("     " + str(detail)[:600])


# ---- facts of 2026-12-01, before the warning names (the main branch at 67b445f) ----
# The 53 controls of then (less the 4 "Dn Channel" that 0.4.3 removed), and the 20 of the channel matrix (0.4.0) that
# keep their name: key -> (name, automatable). Changes since: "output" was "Output" and is "MIDI Out" (the owner,
# 2026-12-03; the key and its values stay), and it is not automatable since 0.4.3 (the owner, 2026-12-06, P2).
KEPT = {
    "table": ("Table", True), "morph": ("Position", True), "rate": ("Rate", True), "sync": ("Sync", True),
    "phase": ("Phase", True), "max_rate": ("Max Rate", True), "output": ("MIDI Out", False), "reset": ("Reset", True),
    "log": ("Log", True), "trace": ("Trace", True), "scan_cycles": ("Scan Cycles", True),
    "scan_range": ("Scan Range", True), "scan_shape": ("Scan Shape", True), "rate_band": ("Rate Range", True),
    "retrig": ("Trigger Mode", True), "scan_on": ("Scan", True),
    "scan_mode": ("Scan Mode", True),
}
for _n in range(1, 5):
    for _k, _name in (("on", "On"), ("format", "Format"), ("cc", "CC"), ("nrpn_msb", "NRPN MSB"),
                      ("nrpn_lsb", "NRPN LSB"), ("depth", "Depth"), ("center", "Center"), ("cc_lsb", "LSB CC")):
        KEPT["d%d_%s" % (_n, _k)] = ("D%d %s" % (_n, _name), True)
# The channel matrix (the spec of 2026-12-04, the owner's "Accept all"): 16 pads "D1 Lane A" .. "D4 Lane D" and 4 lane
# channels "Lane A Channel" .. "Lane D Channel", all automatable
for _c in "ABCD":
    KEPT["lane_%s_chan" % _c.lower()] = ("Lane %s Channel" % _c, True)
    for _n in range(1, 5):
        KEPT["d%d_lane_%s" % (_n, _c.lower())] = ("D%d Lane %s" % (_n, _c), True)
# 0.5 stage 1 (the build spec of 2026-12-07, section 2): `retrig` changes in place, "Retrigger" (Off, On, not
# automatable) becomes "Trigger Mode" with five options and automatable; Free and Retrig keep the values 0 and 1. The 39
# new controls follow at 599 .. 637, all automatable: per destination Min, Max, Curve, Phase, Position, Rate, Freeze, Bend
# Range (D1 at 599, D2 at 607, D3 at 615, D4 at 623), then Freeze, Scan On Trigger, Quantize, then the 4 Min/Max modes.
TRIG_OPTIONS = ["Free", "Retrig", "Hold", "One-shot", "Half"]
STAGE1 = []
for _n in range(1, 5):
    for _k, _name in (("min", "Min"), ("max", "Max"), ("curve", "Curve"), ("phase", "Phase"), ("pos", "Position"),
                      ("rate", "Rate"), ("freeze", "Freeze"), ("bend", "Bend Range")):
        STAGE1.append(("d%d_%s" % (_n, _k), "D%d %s" % (_n, _name)))
STAGE1 += [("freeze", "Freeze"), ("scan_trig", "Scan On Trigger"), ("quantize", "Quantize")]
STAGE1 += [("d%d_mmode" % _n, "D%d Min/Max Mode" % _n) for _n in range(1, 5)]
for _k, _name in STAGE1:
    KEPT[_k] = (_name, True)
# 0.5 stage 2 (the build spec, section 2.2, show/hide of 2026-12-07): 20 screen keys at 638 .. 657, key -> the name
# inside the warning, in params.json order. The view keys first (dN_view: the header keys LEVEL, WAVE, OUT), then the
# engine-derived keys of the panels with two conditions (dN_outfmt, dN_curvepic), then the Bend Range step keys. Reasons
# (O28 (b)): "Plugin screen key" for the views and the step keys, "Plugin visual effect" for the derived keys.
STAGE2 = {}
STAGE2.update({"d%d_view" % _n: "D%d View" % _n for _n in range(1, 5)})
STAGE2.update({"d%d_outfmt" % _n: "D%d Out Format" % _n for _n in range(1, 5)})
STAGE2.update({"d%d_curvepic" % _n: "D%d Curve Picture" % _n for _n in range(1, 5)})
for _n in range(1, 5):
    STAGE2["d%d_bend_prev" % _n] = "D%d Bend -" % _n
    STAGE2["d%d_bend_next" % _n] = "D%d Bend +" % _n
# 0.5 stage 3 (the build spec, section 2.2, table of stage 3): 22 parameters at 658 .. 679 in this order. 11 controls
# (automatable, with their names), then 11 screen keys (key -> the name inside the warning, all "Plugin screen key"):
# the step keys of Steps, Quantize, Random Steps and Random Seed, the page key of the LFO tab and the two hidden rows of
# direct keys (variant C of check 9). Quantize Span (qspan) is a control: MIN-MAX or FULL, automatable (O11).
STAGE3_CTL = [("reverse", "Reverse"), ("skew", "Skew"), ("smooth", "Smooth"), ("steps", "Steps"), ("rnd_mode", "Random Mode"),
              ("rnd_kind", "Random Kind"), ("rnd_amount", "Random Amount"), ("rnd_variance", "Random Variance"),
              ("rnd_steps", "Random Steps"), ("rnd_seed", "Random Seed")]
STAGE3_SCR = {}
for _k, _name in (("steps", "Steps"), ("quantize", "Quantize"), ("rnd_steps", "Random Steps"), ("rnd_seed", "Random Seed")):
    STAGE3_SCR[_k + "_prev"] = _name + " -"
    STAGE3_SCR[_k + "_next"] = _name + " +"
STAGE3_ORDER = [k for k, _ in STAGE3_CTL] + list(STAGE3_SCR) + ["qspan", "lfo_go", "steps_keys", "quant_keys"]
STAGE3_SCR.update({"lfo_go": "LFO Page", "steps_keys": "Steps Keys", "quant_keys": "Quantize Keys"})
for _k, _name in STAGE3_CTL + [("qspan", "Quantize Span")]:
    KEPT[_k] = (_name, True)
# 0.5.2 (the owner, 2026-12-09: Scan RANDOM has its own seed): 4 parameters at 680 .. 683 in this order. Scan Seed, a
# control (0 .. 99, default 0, automatable, no Q-Link), its two step keys and the key the engine derives for the panel of
# the Scan sub-page with two conditions (scan_pane: Scan, and Mode RANDOM), as dN_outfmt (a "Plugin visual effect").
V052_ORDER = ["scan_seed", "scan_seed_prev", "scan_seed_next", "scan_pane"]
V052_SCR = {"scan_seed_prev": "Scan Seed -", "scan_seed_next": "Scan Seed +", "scan_pane": "Scan Pane"}
KEPT["scan_seed"] = ("Scan Seed", True)
# 0.5.7 (the owner's decisions of 2026-12-09): Quantize and Quantize Span per destination. 24 parameters at 684 .. 707, 6
# per destination in this order: dN_quant and dN_qspan (controls, automatable, the options and defaults of the global
# pair; Q13 and Q14 of each Dest bank), then 4 screen keys: the LEVELS step keys and the two rows of the view QUANT (one
# with SEMI for Pitch Bend, one without). The global quantize (633) and qspan (676) are retired: screen parameters, not
# automatable, "legacy" (no MIDI Learn), with the old name and "(0.5.6)" inside the warning.
V057_ORDER, V057_SCR = [], {}
for _n in range(1, 5):
    V057_ORDER += ["d%d_%s" % (_n, k) for k in ("quant", "qspan", "quant_prev", "quant_next", "qkeys", "qkeys7")]
    KEPT["d%d_quant" % _n] = ("D%d Quantize" % _n, True)
    KEPT["d%d_qspan" % _n] = ("D%d Quantize Span" % _n, True)
    V057_SCR.update({"d%d_quant_prev" % _n: "D%d Quantize -" % _n, "d%d_quant_next" % _n: "D%d Quantize +" % _n,
                     "d%d_qkeys" % _n: "D%d Quantize Keys" % _n, "d%d_qkeys7" % _n: "D%d Quantize Keys No Semi" % _n})
RETIRED_057 = {"quantize": "Quantize (0.5.6)", "qspan": "Quantize Span (0.5.6)"}
for _k in RETIRED_057:
    del KEPT[_k]
# 0.5.8 (stage 4, the TRIG tab; the build spec of 2026-12-10): 16 parameters at 708 .. 723 in this order. 9 controls
# (automatable, no Q-Link of their own but Delay and Fade on the Timing bank), then 6 step keys and the page key trig_go
# (as lfo_go, kit patch 05). No Trigger Channel, and no key that the engine derives (MIDI Learn first: nothing reports a
# change while the page is closed).
V058_CTL = [("repeats", "Repeats"), ("trig_notes", "Trigger Notes"), ("trig_note", "Trigger Note"),
            ("reset_quant", "Reset Quantize"), ("delay", "Delay"), ("fade", "Fade"), ("cycle_reset", "Cycle Reset"),
            ("reset_bars", "Bars"), ("delay_mode", "Delay Mode")]
V058_STEPS = [("repeats_prev", "repeats", -1, "Repeats -"), ("repeats_next", "repeats", 1, "Repeats +"),
              ("trig_note_dn10", "trig_note", -10, "Trigger Note -10"), ("trig_note_prev", "trig_note", -1, "Trigger Note -"),
              ("trig_note_next", "trig_note", 1, "Trigger Note +"), ("trig_note_up10", "trig_note", 10, "Trigger Note +10")]
V058_SCR = {k: n for k, _, _, n in V058_STEPS}
V058_SCR["trig_go"] = "TRIG Page"
V058_ORDER = [k for k, _ in V058_CTL] + [k for k, _, _, _ in V058_STEPS] + ["trig_go"]
for _k, _name in V058_CTL:
    KEPT[_k] = (_name, True)
# 0.5.9 (stage 5, the MASTER tab; the build spec of 2026-12-13): 3 controls at 724 .. 726, automatable, the MASTER bank
# with Freeze. No screen key: the page's meters bind the outputs, its Spread pictures bind Spread (MIDI Learn first).
V059_CTL = [("level", "Level"), ("vel_level", "Velocity to Level"), ("spread", "Spread")]
for _k, _name in V059_CTL:
    KEPT[_k] = (_name, True)
NPARAM, NCTL, NSCR = 727, 138, 585
LFO_TAB, TRIG_TAB, DEST_TAB = 1, 2, 3   # the Q-Links' Tab numbers (1-based; fnKeyIndex is one less), 0.5.8
MASTER_TAB, SETUP_TAB = 4, 5            # 0.5.9: MASTER between DEST and SETUP
TAB_ORDER = ["LFO", "TRIG", "DEST", "MASTER", "SETUP"]
# The 4 outputs: renamed so that they sort first (the owner, 2026-12-01), and not automatable as before.
OUTPUTS = {"d%d_mod" % _n: "+ D%d Mod" % _n for _n in range(1, 5)}
# sha256 of "key=old name\n" for the 513 screen parameters of 2026-12-01 that 0.4.3 keeps, in the order of params.json
# (the 586 of 2026-12-01 less the 8 step keys of Dn Channel, lf_01 .. lf_64 and lptr)
OLD_NAMES_SHA = "1b9293760931617d8adaca058e8fe1ee822899b2b6131b09becc14389a410915"
# The 13 screen parameters of the channel matrix (0.4.0): key -> the name inside the warning, in params.json order
NEW_SCREEN = {"lane_%s_chan_%s" % (_c.lower(), _s): "Lane %s Chan %s" % (_c, _m) for _c in "ABCD"
              for _s, _m in (("prev", "-"), ("next", "+"))}
NEW_SCREEN["route_go"] = "Go to Route"
NEW_SCREEN.update({"d%d_go" % _n: "Go to D%d" % _n for _n in range(1, 5)})
# The 33 parameters of the channel matrix, after d4_mod: indexes 566 .. 598 in this order (0.4.2: 644 .. 680, with the
# 4 lane flags dN_lanes that 0.4.3 removed)
NEW_KEYS = (["d%d_lane_%s" % (_n, _c) for _n in range(1, 5) for _c in "abcd"] + ["lane_%s_chan" % _c for _c in "abcd"] +
            list(NEW_SCREEN))
# The 82 parameters that 0.4.3 removed (the owner's decisions of 2026-12-06), with their index in 0.4.2: Dn Channel, its
# step keys, the Fill and Pointer layers of the playhead demo, Playhead Look and the lane flags.
REMOVED_043 = sorted(
    [(16 + 23 * _i, "d%d_chan" % (_i + 1)) for _i in range(4)] +
    [(32 + 23 * _i + _j, "d%d_chan_%s" % (_i + 1, _s)) for _i in range(4) for _j, _s in enumerate(("prev", "next"))] +
    [(512 + _c, "lf_%02d" % _c) for _c in range(1, 65)] + [(577, "lptr"), (580, "ph_style")] +
    [(671 + _n, "d%d_lanes" % _n) for _n in range(1, 5)])
REMOVED_KEYS = {k for _, k in REMOVED_043}
# sha256 of params.lock. Saved projects bind parameters by index (MPC's recorded automation: 4096 + the index), so the
# file only ever grows at its end. Once, at 0.4.3, it was renumbered: the owner's decisions of 2026-12-06 removed the 82
# parameters above, before a first public release (the kit's GEN_VST_RELOCK=1, one build). Before that the fixed part
# was the first 644 lines (LOCK644_SHA "2f9626d3d01b14d0bb1181a620f8e8fdc1c524b72bd56d55f859e77449a6e7f0", history
# only) and 0.4.2's whole lock was LOCK042_SHA. From 0.4.3 on: LOCK599_SHA, the first 599 lines, never changes;
# LOCK_SHA is all of it, and a new parameter changes it, and the counts below, on purpose.
LOCK042_SHA = "d007d1f4d2593ef1a8604c8595e9713f3ad5ca29e472a3e2cbcc297b5caab3f3"
LOCK599_SHA = "d76fd0aaa8169ed2c5febc51cd8723fa3e7620ac5e2e3356493db113d069783b"
LOCK_SHA = "c28d69f2588c56adf929be6f358329b8e1166eb846346774c15ee43cf2057562"   # 0.5.9: 727 lines (0.5.8: 69ddba4c..., 724 lines; 0.5.7: b28e3c1f..., 708 lines; 0.5.2: b1ccdda3..., 684 lines; 0.5 stage 3: 2b44625f..., 680 lines; stage 2: b199f826..., 658 lines; stage 1: 48ed8471..., 638 lines)
# The defaults of the 16 Route pads (the owner, 2026-12-06): D1 on lane A, D2 on B, D3 on C, D4 on D. engine.c create()
# must agree (sim_test checks the engine side).
PAD_DEFAULTS = {"d%d_lane_%s" % (_n, _c): "On" if "abcd".index(_c) == _n - 1 else "Off"
                for _n in range(1, 5) for _c in "abcd"}
# The form of a warning name, written out again here: the reason texts and the count of each.
FORM = re.compile(r"~ Not a mod source: try D([1-4]) Mod\. "
                  r"(Plugin visual effect|Plugin screen text|Plugin screen key|Retired setting) "
                  r"\((.+)\)")
# 0.5 stage 2: visual effect 442 + 8 derived, screen key 77 + 4 views + 8 Bend Range step keys; stage 3: screen key + 11;
# 0.5.2: visual effect + 1 (scan_pane), screen key + 2 (the Scan Seed step keys); 0.5.7: screen key + 16 (the LEVELS
# step keys and the two rows of each destination), retired + 2 (the global Quantize and Quantize Span); 0.5.8: screen
# key + 7 (the 6 step keys of Repeats and Trigger Note, the page key trig_go)
REASON_COUNT = {"Plugin visual effect": 451, "Plugin screen text": 6, "Plugin screen key": 125, "Retired setting": 3}

with open(os.path.join(HERE, "params.json")) as f:
    text = f.read()
params = json.loads(text)
keys = [p["key"] for p in params]


def groups(plist):
    g = {"output": [], "control": [], "screen": []}
    for p in plist:
        g[pn.group(p["key"])].append(p)
    return g


by_group = groups(params)


# T1.1: the counts
def counts_ok(plist):
    g = groups(plist)
    return [len(g[x]) for x in ("output", "control", "screen")] == [4, NCTL, NSCR] and len({p["key"] for p in plist}) == NPARAM


# T1.2: no removed key, and the old names of the screen parameters that stay
def old_names(plist):
    out = []
    for p in plist:
        m = FORM.fullmatch(p["name"])
        if m and pn.marked(p["key"]) and p["key"] not in NEW_SCREEN and p["key"] not in STAGE2 and \
                p["key"] not in STAGE3_SCR and p["key"] not in V052_SCR and p["key"] not in V057_SCR and \
                p["key"] not in RETIRED_057 and p["key"] not in V058_SCR:
            out.append("%s=%s\n" % (p["key"], m.group(3)))
    return out


def none_removed(plist):
    olds = old_names(plist)
    return (not any(p["key"] in REMOVED_KEYS for p in plist) and len(olds) == 513
            and hashlib.sha256("".join(olds).encode()).hexdigest() == OLD_NAMES_SHA)


# T1.6: the pad defaults
def defaults_ok(plist):
    return {p["key"]: p.get("default") for p in plist if p["key"] in PAD_DEFAULTS} == PAD_DEFAULTS


# 1. the names
check("the groups: %d outputs, %d controls, %d screen parameters (want 4, %d, %d), %d keys (want %d)" % (
    len(by_group["output"]), len(by_group["control"]), len(by_group["screen"]), NCTL, NSCR, len(set(keys)), NPARAM),
      counts_ok(params))
marked = by_group["screen"]
check("params.json follows the rule of param_names.py, and a second run of the rule changes nothing",
      pn.rewrite(text) == text and pn.rewrite(pn.rewrite(text)) == text)

bad, reasons, news = [], dict.fromkeys(REASON_COUNT, 0), {}
for p in marked:
    m = FORM.fullmatch(p["name"])
    if not m:
        bad.append("%s: %r has not the form" % (p["key"], p["name"]))
        continue
    dest = re.match(r"d([1-4])_", p["key"])
    if int(m.group(1)) != (int(dest.group(1)) if dest else 1):
        bad.append("%s: %r names another destination" % (p["key"], p["name"]))
    if not re.fullmatch(r"~ Not a mod source: try D[1-4] Mod\.", p["name"][:31]):
        bad.append("%s: the first 31 characters are %r" % (p["key"], p["name"][:31]))
    reasons[m.group(2)] += 1
    if p["key"] in NEW_SCREEN or p["key"] in STAGE2 or p["key"] in STAGE3_SCR or p["key"] in V052_SCR or \
            p["key"] in V057_SCR or p["key"] in RETIRED_057 or p["key"] in V058_SCR:
        news[p["key"]] = m.group(3)
check("each of the %d warning names" % NSCR + " has the form and names its own destination (%d wrong)" % len(bad), not bad,
      "; ".join(bad[:4]))
tilde = [p["key"] for p in params if p["name"].startswith("~ ")]
warned = [p["key"] for p in params if p["name"].startswith("~ Not a mod source: try D")]
check("every name with the marker \"~ \" is a warning name that starts with \"~ Not a mod source: try D\", and the "
      "marked ones are exactly the %d screen parameters (%d with the marker, %d warnings)" % (NSCR, len(tilde), len(warned)),
      tilde == warned == [p["key"] for p in params if pn.marked(p["key"])] and len(tilde) == NSCR)
out_names = [(p["key"], p["name"]) for p in by_group["output"]]
check("the outputs are named %s" % ", ".join('"%s"' % n for _, n in out_names),
      out_names == sorted(OUTPUTS.items()) and [n for _, n in out_names] == ["+ D1 Mod", "+ D2 Mod", "+ D3 Mod", "+ D4 Mod"])
check("the reason texts: %s" % ", ".join("%d %s" % (reasons[r], r) for r in REASON_COUNT), reasons == REASON_COUNT)
check("none of the 82 removed keys is in params.json, and the old name inside each warning is the name of 2026-12-01 "
      "(a digest of all 513)", none_removed(params))
check("the 13 screen parameters of the channel matrix, the 20 of 0.5 stage 2, the 11 of stage 3, the 3 of 0.5.2, the 16 "
      "of 0.5.7 and its 2 retired ones, the 7 of 0.5.8 have their names (%d of 13, %d of 20, %d of 11, %d of 3, %d of 16, "
      "%d of 2, %d of 7)" % (
          sum(news.get(k) == v for k, v in NEW_SCREEN.items()), sum(news.get(k) == v for k, v in STAGE2.items()),
          sum(news.get(k) == v for k, v in STAGE3_SCR.items()), sum(news.get(k) == v for k, v in V052_SCR.items()),
          sum(news.get(k) == v for k, v in V057_SCR.items()), sum(news.get(k) == v for k, v in RETIRED_057.items()),
          sum(news.get(k) == v for k, v in V058_SCR.items())),
      news == dict(NEW_SCREEN, **STAGE2, **STAGE3_SCR, **V052_SCR, **V057_SCR, **RETIRED_057, **V058_SCR)
      and len(NEW_SCREEN) == 13 and len(STAGE2) == 20 and len(STAGE3_SCR) == 11 and len(V052_SCR) == 3
      and len(V057_SCR) == 16 and len(V058_SCR) == 7)
longest = max(params, key=lambda p: len(p["name"]))
commas = [p["key"] for p in params if "," in p["name"]]
check("no comma in a name (%d), and the longest name has %d characters (at most 80): %s %r" % (
    len(commas), len(longest["name"]), longest["key"], longest["name"]), not commas and len(longest["name"]) <= 80)
kept_bad = [k for k in keys if pn.group(k) == "control" and (k not in KEPT or KEPT[k][0] != params[keys.index(k)]["name"])]
check("the %d control names are as fixed here" % NCTL + " (%d wrong)" % len(kept_bad), not kept_bad and len(KEPT) == NCTL, kept_bad[:6])
check("the 16 Route pads have their defaults: D1 Lane A, D2 Lane B, D3 Lane C and D4 Lane D On, the other 12 Off",
      defaults_ok(params))

# 2. the flags
auto_scr = [p["key"] for p in marked if p.get("automatable", True) is not False]
check("the %d marked parameters are not automatable (%d are)" % (NSCR, len(auto_scr)), not auto_scr, auto_scr[:6])
auto_bad = [p["key"] for p in by_group["control"] if (p.get("automatable", True) is not False) != KEPT[p["key"]][1]]
auto_bad += [p["key"] for p in by_group["output"] if p.get("automatable", True) is not False]
n_auto = sum(1 for p in by_group["output"] + by_group["control"] if p.get("automatable", True) is not False)
check("the 142 others have their flag: %d automatable, %d not (want 137 and 5: the outputs and MIDI Out; %d wrong)" % (
    n_auto, 142 - n_auto, len(auto_bad)), not auto_bad and n_auto == 137)

# 3. the order
with open(os.path.join(HERE, "params.lock"), "rb") as f:
    lock = f.read()


def old_order_kept(lock_bytes):
    """True when the first 599 lines of a params.lock are those that 0.4.3 fixed (each index kept since)."""
    lines = lock_bytes.split(b"\n")
    if len(lines) < 600:
        return False
    return hashlib.sha256(b"\n".join(lines[:599]) + b"\n").hexdigest() == LOCK599_SHA


def removed_exactly(lock_bytes):
    """True when the 82 keys of REMOVED_043, put back at their 0.4.2 indexes, give 0.4.2's lock: the renumbering of 0.4.3
    removed exactly these and moved nothing else."""
    lines = lock_bytes.decode().split("\n")[:599]
    if any(k in REMOVED_KEYS for k in lines):
        return False
    for i, k in REMOVED_043:
        lines.insert(i, k)
    return hashlib.sha256("".join(k + "\n" for k in lines).encode()).hexdigest() == LOCK042_SHA


check("params.lock keeps the 599 indexes of 0.4.3 (the digest of its first 599 lines), it is unchanged since (its "
      "digest), and each of its %d keys has its index in params.json" % len(keys),
      old_order_kept(lock) and hashlib.sha256(lock).hexdigest() == LOCK_SHA and lock.decode().split("\n")[:-1] == keys)
check("the renumbering of 0.4.3 removed exactly the 82 keys of REMOVED_043 from 0.4.2's lock and moved nothing else",
      removed_exactly(lock) and len(REMOVED_043) == 82)
check("the channel matrix's 33 parameters: indexes %d .. %d (want 566 .. 598), the outputs at %d .. %d (want 562 .. 565)" % (
    keys.index(NEW_KEYS[0]), keys.index(NEW_KEYS[-1]), keys.index("d1_mod"), keys.index("d4_mod")),
      keys[566:599] == NEW_KEYS and len(NEW_KEYS) == 33 and keys[562:566] == list(OUTPUTS))


def retired_ok(by):
    """0.5.7: the global Quantize and Quantize Span keep their index and options, and are retired: the warning with the old
    name and "(0.5.6)", not automatable, "legacy" (the kit keeps them from MIDI Learn)."""
    return all(FORM.fullmatch(by[k]["name"]) and FORM.fullmatch(by[k]["name"]).group(2, 3) == ("Retired setting", old)
               and by[k].get("automatable") is False and by[k].get("legacy") is True for k, old in RETIRED_057.items())


def stage1_ok(plist):
    """0.5 stage 1: indexes 599 .. 637 hold the 39 keys of STAGE1 in order, with their names, automatable; `retrig` at 503
    has the five options, Free first, and is automatable; each dN_mmode has Clip and Scale, default Clip."""
    ks = [p["key"] for p in plist]
    by = {p["key"]: p for p in plist}
    if ks[599:638] != [k for k, _ in STAGE1] or len(ks) != NPARAM or ks[503] != "retrig":
        return False
    if any(by[k]["name"] != name or by[k].get("automatable", True) is not True for k, name in STAGE1 if k not in RETIRED_057):
        return False
    if not retired_ok(by):
        return False
    r = by["retrig"]
    if r.get("options") != TRIG_OPTIONS or r.get("default") != "Free" or r.get("automatable", True) is not True:
        return False
    return all(by["d%d_mmode" % n].get("options") == ["Clip", "Scale"] and by["d%d_mmode" % n].get("default") == "Clip"
               and by["d%d_mmode" % n].get("follow_host") is True for n in range(1, 5))   # Q11 of the Dest bank (spec 2.1)


check("0.5 stage 1: indexes 599 .. 637 hold its 39 keys in order (D1 Min at 599, Freeze at 631, D4 Min/Max Mode at 637), "
      "all automatable; Trigger Mode (retrig, 503) has Free, Retrig, Hold, One-shot, Half and is automatable; each Min/Max "
      "Mode is Clip or Scale, default Clip, and follows the host (a Q-Link turns it, stage 2)",
      stage1_ok(params) and len(STAGE1) == 39)
_pl = copy.deepcopy(params)
_pl[600], _pl[601] = _pl[601], _pl[600]
_pr = copy.deepcopy(params)
next(p for p in _pr if p["key"] == "retrig")["automatable"] = False
_pm = copy.deepcopy(params)
next(p for p in _pm if p["key"] == "d3_mmode")["default"] = "Scale"
check("fail controls of 0.5 stage 1: d1_max and d1_curve swapped, Trigger Mode not automatable, and D3 Min/Max Mode with "
      "default Scale each fail the check", not stage1_ok(_pl) and not stage1_ok(_pr) and not stage1_ok(_pm))



OUTFMT_057 = ["Quant", "Quant-Bend"]                     # 0.5.7: the view QUANT's states after the old ones
CURVEPIC_057 = ["Span-Min-Max", "Span-Full", "Semi-Off-Min-Max", "Semi-Off-Full"]


def stage2_ok(plist):
    """0.5 stage 2: indexes 638 .. 657 hold the 20 keys of STAGE2 in order, screen keys (not automatable, checked above).
    dN_view: Level, Wave, Out, Quant (0.5.7), default Level. dN_outfmt: None, the options of dN_format, then OUTFMT_057,
    default None. dN_curvepic: Hidden, the options of dN_curve, then CURVEPIC_057, default "0" (the value at view Level and Curve 0). Both derived keys follow
    the host and refresh the display (U 42, U 182), and are "live" (the engine sets them, not the host). The step keys are momentary steps of dN_bend by -1 and +1."""
    ks = [p["key"] for p in plist]
    by = {p["key"]: p for p in plist}
    if ks[638:658] != list(STAGE2) or len(ks) != NPARAM:
        return False
    for n in range(1, 5):
        d = "d%d_" % n
        v, o, c = by[d + "view"], by[d + "outfmt"], by[d + "curvepic"]
        if v.get("options") != ["Level", "Wave", "Out", "Quant"] or v.get("default") != "Level":
            return False
        if o.get("options") != ["None"] + by[d + "format"]["options"] + OUTFMT_057 or o.get("default") != "None":
            return False
        if c.get("options") != ["Hidden"] + by[d + "curve"]["options"] + CURVEPIC_057 or c.get("default") != "0":
            return False
        if any(x.get("follow_host") is not True or x.get("refresh_display") is not True or x.get("live") is not True
               for x in (o, c)):
            return False
        for s, dl in (("prev", -1), ("next", 1)):
            b = by["%sbend_%s" % (d, s)]
            if b.get("momentary") is not True or b.get("step_of") != d + "bend" or b.get("step_delta") != dl:
                return False
    return True


check("0.5 stage 2: indexes 638 .. 657 hold its 20 screen keys in order (D1 View at 638, D1 Out Format at 642, D1 Curve "
      "Picture at 646, D1 Bend - at 650); View is Level, Wave, Out, Quant (default Level); Out Format is None, the 4 "
      "formats, Quant, Quant-Bend (default None); Curve Picture is Hidden, the 7 curves and the 4 span states (default 0); both derived keys follow the host, refresh "
      "the display and are live; the Bend Range keys step by -1 and +1", stage2_ok(params) and len(STAGE2) == 20)
_s2 = []
_p = copy.deepcopy(params); _p[639], _p[640] = _p[640], _p[639]; _s2.append(_p)                      # D2 and D3 View swapped
_p = copy.deepcopy(params); next(p for p in _p if p["key"] == "d1_view")["default"] = "Wave"; _s2.append(_p)
_p = copy.deepcopy(params); del next(p for p in _p if p["key"] == "d3_outfmt")["refresh_display"]; _s2.append(_p)
_p = copy.deepcopy(params); next(p for p in _p if p["key"] == "d2_curvepic")["default"] = "Hidden"; _s2.append(_p)
_p = copy.deepcopy(params); next(p for p in _p if p["key"] == "d4_bend_next")["step_delta"] = -1; _s2.append(_p)
_p = copy.deepcopy(params); del next(p for p in _p if p["key"] == "d2_mmode")["follow_host"]; _s2.append(_p)
check("fail controls of 0.5 stage 2: D2 and D3 View swapped, D1 View default Wave, D3 Out Format without refresh_display, "
      "D2 Curve Picture default Hidden, D4 Bend + stepping by -1 each fail the stage 2 check; D2 Min/Max Mode without "
      "follow_host fails the stage 1 check (%s)" % "".join("y" if c else "N" for c in
                                                             [not stage2_ok(x) for x in _s2[:5]] + [not stage1_ok(_s2[5])]),
      all(not stage2_ok(x) for x in _s2[:5]) and not stage1_ok(_s2[5]))



def stage3_ok(plist):
    """0.5 stage 3: indexes 658 .. 679 hold STAGE3_ORDER. Reverse Off/On and Random Mode Off/Add/Replace follow the host;
    Skew 0 .. 100 default 50, Smooth 0 .. 100 default 0, Steps 1 .. 32 default 1, Random Amount default 50, Variance
    default 100, Random Steps 1 .. 16 default 4, Seed 0 .. 99 default 0 (every default leaves the output of 0.4.9);
    Quantize Span Min-Max / Full, default Min-Max, automatable; Scan Mode has Smooth, Step, Random. The step keys step
    their value by -1 and +1; lfo_go is a momentary screen key, not automatable; the rows have the options of variant C
    with Other last."""
    ks = [p["key"] for p in plist]
    by = {p["key"]: p for p in plist}
    if ks[658:680] != STAGE3_ORDER or len(ks) != NPARAM:
        return False
    if by["scan_mode"].get("options") != ["Smooth", "Step", "Random"]:
        return False
    want = {"reverse": (["Off", "On"], "Off"), "rnd_mode": (["Off", "Add", "Replace"], "Off"),
            "rnd_kind": (["Stepped", "Smooth"], "Stepped"), "qspan": (["Min-Max", "Full"], "Min-Max"),
            "steps_keys": (["Off", "2", "3", "4", "6", "8", "12", "16", "24", "32", "Other"], "Off"),
            "quant_keys": (["Off", "2", "3", "4", "8", "12", "16", "SEMI", "Other"], "Off")}
    if any(by[k].get("options") != o or by[k].get("default") != d for k, (o, d) in want.items()):
        return False
    if by["reverse"].get("follow_host") is not True or by["rnd_mode"].get("follow_host") is not True:
        return False
    nums = {"skew": (0, 100, 50), "smooth": (0, 100, 0), "steps": (1, 32, 1), "rnd_amount": (0, 100, 50),
            "rnd_variance": (0, 100, 100), "rnd_steps": (1, 16, 4), "rnd_seed": (0, 99, 0)}
    if any((by[k].get("min"), by[k].get("max"), by[k].get("default")) != v for k, v in nums.items()):
        return False
    if any(by[k].get("automatable", True) is not True for k, _ in STAGE3_CTL) or not retired_ok(by):
        return False
    for k in ("steps", "quantize", "rnd_steps", "rnd_seed"):
        for s, dl in (("prev", -1), ("next", 1)):
            b = by["%s_%s" % (k, s)]
            if b.get("momentary") is not True or b.get("step_of") != k or b.get("step_delta") != dl:
                return False
    g = by["lfo_go"]
    return (g.get("momentary") is True and g.get("automatable") is False and pn.group("lfo_go") == "screen"
            and all(by[k].get("automatable") is False for k in STAGE3_SCR))


check("0.5 stage 3: indexes 658 .. 679 hold its 22 parameters in order (Reverse at 658, Steps - at 668, Quantize Span at "
      "676, lfo_go at 677, quant_keys at 679) with their options, ranges and defaults; Scan Mode is Smooth, Step, Random; "
      "Quantize Span is retired (0.5.7); lfo_go and the rows are screen keys, not automatable",
      stage3_ok(params) and len(STAGE3_ORDER) == 22)
_s3 = []
_p = copy.deepcopy(params); _p[659], _p[660] = _p[660], _p[659]; _s3.append(_p)                      # Skew and Smooth swapped
_p = copy.deepcopy(params); next(p for p in _p if p["key"] == "qspan")["automatable"] = True; _s3.append(_p)
_p = copy.deepcopy(params); next(p for p in _p if p["key"] == "lfo_go")["automatable"] = True; _s3.append(_p)
_p = copy.deepcopy(params); next(p for p in _p if p["key"] == "scan_mode")["options"] = ["Smooth", "Step"]; _s3.append(_p)
_p = copy.deepcopy(params); next(p for p in _p if p["key"] == "skew")["default"] = 0; _s3.append(_p)
check("fail controls of 0.5 stage 3: Skew and Smooth swapped, the retired Quantize Span automatable, lfo_go automatable, Scan Mode "
      "with 2 options, Skew default 0 each fail the check (%s)" % "".join("y" if not stage3_ok(x) else "N" for x in _s3),
      all(not stage3_ok(x) for x in _s3))

def v052_ok(plist):
    """0.5.2: indexes 680 .. 683 hold V052_ORDER. Scan Seed 0 .. 99, default 0, a whole number, automatable; its step keys
    step it by -1 and +1, momentary, not automatable; scan_pane is Grey-Cycles, Grey-Seed, Cycles, Seed (default
    Grey-Cycles: Scan off, Mode Smooth), follows the host, refreshes the display, is live and not automatable."""
    ks = [p["key"] for p in plist]
    by = {p["key"]: p for p in plist}
    if ks[680:684] != V052_ORDER or len(ks) != NPARAM:
        return False
    s = by["scan_seed"]
    if (s.get("min"), s.get("max"), s.get("default"), s.get("display")) != (0, 99, 0, "int") or \
            s.get("automatable", True) is not True or s["name"] != "Scan Seed":
        return False
    for sfx, dl in (("prev", -1), ("next", 1)):
        b = by["scan_seed_" + sfx]
        if b.get("momentary") is not True or b.get("step_of") != "scan_seed" or b.get("step_delta") != dl or \
                b.get("automatable") is not False:
            return False
    c = by["scan_pane"]
    return (c.get("options") == ["Grey-Cycles", "Grey-Seed", "Cycles", "Seed"] and c.get("default") == "Grey-Cycles"
            and all(c.get(f) is True for f in ("follow_host", "refresh_display", "live"))
            and c.get("automatable") is False)


check("0.5.2: indexes 680 .. 683 hold Scan Seed (0 .. 99, default 0, automatable), Scan Seed - and + (step keys of -1 "
      "and +1) and scan_pane (Grey-Cycles, Grey-Seed, Cycles, Seed; default Grey-Cycles; follows the host, refreshes "
      "the display, live)", v052_ok(params))
_v5 = []
_p = copy.deepcopy(params); _p[681], _p[682] = _p[682], _p[681]; _v5.append(_p)                      # the step keys swapped
_p = copy.deepcopy(params); next(p for p in _p if p["key"] == "scan_seed")["max"] = 100; _v5.append(_p)
_p = copy.deepcopy(params); next(p for p in _p if p["key"] == "scan_seed_next")["step_of"] = "rnd_seed"; _v5.append(_p)
_p = copy.deepcopy(params); del next(p for p in _p if p["key"] == "scan_pane")["live"]; _v5.append(_p)
_p = copy.deepcopy(params); next(p for p in _p if p["key"] == "scan_pane")["options"] = ["Cycles", "Seed"]; _v5.append(_p)
check("fail controls of 0.5.2: the step keys swapped, Scan Seed max 100, Scan Seed + stepping the Random Seed, scan_pane "
      "not live, scan_pane with 2 options each fail the check (%s)" % "".join("y" if not v052_ok(x) else "N" for x in _v5),
      all(not v052_ok(x) for x in _v5))


def v057_ok(plist):
    """0.5.7: indexes 684 .. 707 hold V057_ORDER. dN_quant 1 .. 17 (1 Off, 17 SEMI), default 1, a whole number with the
    engine's text, automatable, as the global one was; dN_qspan Min-Max / Full, default Min-Max, automatable; the step keys
    step dN_quant by -1 and +1, momentary; dN_qkeys has the options of quant_keys, dN_qkeys7 the same without SEMI; the
    four screen keys are not automatable. The global pair is retired (retired_ok)."""
    ks = [p["key"] for p in plist]
    by = {p["key"]: p for p in plist}
    if ks[684:708] != V057_ORDER or len(ks) != NPARAM or not retired_ok(by):
        return False
    row = by["quant_keys"]["options"]
    for n in range(1, 5):
        d = "d%d_" % n
        q, sp = by[d + "quant"], by[d + "qspan"]
        if (q.get("min"), q.get("max"), q.get("default"), q.get("display"), q.get("dynamic_display")) != (1, 17, 1, "int", True):
            return False
        if sp.get("options") != ["Min-Max", "Full"] or sp.get("default") != "Min-Max":
            return False
        if any(x.get("automatable", True) is not True for x in (q, sp)):
            return False
        for s_, dl in (("prev", -1), ("next", 1)):
            b = by[d + "quant_" + s_]
            if b.get("momentary") is not True or b.get("step_of") != d + "quant" or b.get("step_delta") != dl:
                return False
        if by[d + "qkeys"].get("options") != row or by[d + "qkeys7"].get("options") != [o for o in row if o != "SEMI"]:
            return False
        if any(by[d + k].get("automatable") is not False for k in ("quant_prev", "quant_next", "qkeys", "qkeys7")):
            return False
    return True


check("0.5.7: indexes 684 .. 707 hold 6 parameters per destination (D1 Quantize at 684, D1 Quantize Span at 685, D4 "
      "Quantize Keys No Semi at 707): Quantize 1 .. 17 default Off, Quantize Span Min-Max or Full, both automatable; the "
      "LEVELS step keys; the two rows (with SEMI, without it); the global Quantize and Quantize Span retired",
      v057_ok(params) and len(V057_ORDER) == 24)
_v7 = []
_p = copy.deepcopy(params); _p[684], _p[685] = _p[685], _p[684]; _v7.append(_p)                      # D1 Quantize and Span swapped
_p = copy.deepcopy(params); next(p for p in _p if p["key"] == "d2_quant")["automatable"] = False; _v7.append(_p)
_p = copy.deepcopy(params); next(p for p in _p if p["key"] == "d3_qkeys7")["options"] = by_group and \
    next(p for p in params if p["key"] == "quant_keys")["options"]; _v7.append(_p)          # the row without SEMI with SEMI
_p = copy.deepcopy(params); next(p for p in _p if p["key"] == "quantize")["automatable"] = True; _v7.append(_p)
_p = copy.deepcopy(params); next(p for p in _p if p["key"] == "d4_quant_next")["step_of"] = "quantize"; _v7.append(_p)
check("fail controls of 0.5.7: D1 Quantize and Span swapped, D2 Quantize not automatable, D3's row without SEMI with "
      "SEMI, the retired Quantize automatable, D4 Quantize + stepping the global each fail the check (%s)" % "".join(
          "y" if not v057_ok(x) else "N" for x in _v7), all(not v057_ok(x) for x in _v7))


def v058_ok(plist):
    """0.5.8: indexes 708 .. 723 hold V058_ORDER (appended only). Repeats 1 .. 16 default 1 and Trigger Note 0 .. 127
    default 60, whole numbers; Trigger Notes, Reset Quantize, Cycle Reset, Bars and Delay Mode option lists with the
    spec's options and defaults; Delay 0 .. 10 and Fade -10 .. 10 (centre off), default 0, with the engine's text; all
    nine automatable. The step keys step their control by their delta, momentary; the 7 screen keys are not
    automatable. trig_go is a momentary 0 .. 1 key, as lfo_go."""
    ks = [p["key"] for p in plist]
    by = {p["key"]: p for p in plist}
    if ks[708:724] != V058_ORDER or len(ks) != NPARAM:
        return False
    nums = {"repeats": (1, 16, 1, "int", None), "trig_note": (0, 127, 60, "int", None),
            "delay": (0, 10, 0, None, True), "fade": (-10, 10, 0, None, True)}
    for k, w in nums.items():
        p = by[k]
        if (p.get("min"), p.get("max"), p.get("default"), p.get("display"), p.get("dynamic_display")) != w or "options" in p:
            return False
    opts = {"trig_notes": (["Each Note", "First Note", "One Note"], "Each Note"),
            "reset_quant": (["Off", "1/16", "Beat", "Bar"], "Off"),
            "cycle_reset": (["Off", "Play Start", "Every N Bars"], "Off"),
            "reset_bars": (["1", "2", "4", "8", "16", "32", "64"], "4"), "delay_mode": (["Wait", "Run"], "Wait")}
    for k, (o, d) in opts.items():
        if by[k].get("options") != o or by[k].get("default") != d:
            return False
    if any(by[k].get("automatable", True) is not True for k, _ in V058_CTL):
        return False
    for k, t, dl, _ in V058_STEPS:
        b = by[k]
        if b.get("momentary") is not True or b.get("step_of") != t or b.get("step_delta") != dl:
            return False
    g = by["trig_go"]
    if (g.get("min"), g.get("max"), g.get("default"), g.get("momentary")) != (0, 1, 0, True):
        return False
    return all(by[k].get("automatable") is False and pn.group(k) == "screen" for k in V058_SCR)


check("0.5.8: indexes 708 .. 723 hold the TRIG tab's 16 parameters (Repeats at 708, Delay Mode at 716, trig_go at 723): "
      "9 automatable controls with the spec's ranges, options and defaults, 6 step keys, the page key",
      v058_ok(params) and len(V058_ORDER) == 16)
_v8 = []
_p = copy.deepcopy(params); _p[712], _p[713] = _p[713], _p[712]; _v8.append(_p)                      # Delay and Fade swapped
_p = copy.deepcopy(params); next(p for p in _p if p["key"] == "reset_bars")["default"] = "2"; _v8.append(_p)
_p = copy.deepcopy(params); next(p for p in _p if p["key"] == "fade")["min"] = 0; _v8.append(_p)
_p = copy.deepcopy(params); next(p for p in _p if p["key"] == "trig_note_up10")["step_delta"] = 1; _v8.append(_p)
_p = copy.deepcopy(params); next(p for p in _p if p["key"] == "delay_mode")["automatable"] = False; _v8.append(_p)
_p = copy.deepcopy(params); _p.insert(708, _p.pop()); _v8.append(_p)                                  # trig_go first
check("fail controls of 0.5.8: Delay and Fade swapped, Bars default 2, Fade not bipolar, Trigger Note +10 stepping 1, "
      "Delay Mode not automatable, trig_go at 708 each fail the check (%s)" % "".join(
          "y" if not v058_ok(x) else "N" for x in _v8), all(not v058_ok(x) for x in _v8))


def v059_ok(plist):
    """0.5.9: indexes 724 .. 726 hold Level (0 .. 100 %, default 100), Velocity to Level (0 .. 100 %, default 0) and Spread
    (0 .. 90 deg, default 0, whole numbers), automatable controls, numbers (no options)."""
    ks = [p["key"] for p in plist]
    by = {p["key"]: p for p in plist}
    if ks[724:] != [k for k, _ in V059_CTL] or len(ks) != NPARAM:
        return False
    want = {"level": (0, 100, 100, "%", None), "vel_level": (0, 100, 0, "%", None), "spread": (0, 90, 0, "deg", "int")}
    for k, w in want.items():
        q = by[k]
        if (q.get("min"), q.get("max"), q.get("default"), q.get("unit"), q.get("display")) != w or "options" in q:
            return False
        if q.get("automatable", True) is not True or pn.group(k) != "control":
            return False
    return True


check("0.5.9: indexes 724 .. 726 hold the MASTER tab's 3 controls (Level 0 .. 100 %% default 100, Velocity to Level 0 .. "
      "100 %% default 0, Spread 0 .. 90 deg default 0 in whole degrees), automatable, no screen key (%s)" % v059_ok(params),
      v059_ok(params))
_v9 = []
_p = copy.deepcopy(params); _p[724], _p[725] = _p[725], _p[724]; _v9.append(_p)                      # Level and Velocity swapped
_p = copy.deepcopy(params); next(p for p in _p if p["key"] == "level")["default"] = 0; _v9.append(_p)
_p = copy.deepcopy(params); del next(p for p in _p if p["key"] == "spread")["display"]; _v9.append(_p)
_p = copy.deepcopy(params); next(p for p in _p if p["key"] == "vel_level")["automatable"] = False; _v9.append(_p)
_p = copy.deepcopy(params); next(p for p in _p if p["key"] == "spread")["max"] = 360; _v9.append(_p)
check("fail controls of 0.5.9: Level and Velocity swapped, Level default 0, Spread not whole degrees, Velocity to Level not "
      "automatable, Spread up to 360 each fail the check (%s)" % "".join("y" if not v059_ok(x) else "N" for x in _v9),
      all(not v059_ok(x) for x in _v9))
_c = [p for p in params if p["key"] != "scan_seed"]
check("counts fail control: params.json without Scan Seed fails the counts (%s)" % (not counts_ok(_c)), not counts_ok(_c))

# fail controls: the rule and the form refuse wrong input
def changed(old, new):
    """params.json's text with one line made wrong."""
    assert text.count(old) == 1, old
    return text.replace(old, new)


ctl = []
ctl.append(FORM.fullmatch("Plugin visual effect: not a mod source (D1 Out 01)") is None)       # the warning is not first
ctl.append(FORM.fullmatch("Not a mod source: try D1 Mod. Plugin visual effect (D1 Out 01)") is None)  # no marker
ctl.append(pn.rewrite(changed('"name": "~ Not a mod source: try D2 Mod. Plugin visual effect (D2 Out 17)"',
                              '"name": "~ Not a mod source: try D1 Mod. Plugin visual effect (D2 Out 17)"')) == text)
ctl.append(pn.rewrite(changed('"name": "~ Not a mod source: try D1 Mod. Plugin screen key (D1 CC -)", "momentary": true, '
                              '"step_of": "d1_cc", "step_delta": -1, "automatable": false',
                              '"name": "D1 CC -", "momentary": true, "step_of": "d1_cc", "step_delta": -1')) == text)
ctl.append(pn.rewrite(changed('"name": "~ Not a mod source: try D3 Mod. Plugin visual effect (D3 Out 05)"',
                              '"name": "Not a mod source: try D3 Mod. Plugin visual effect (D3 Out 05)"')) == text)
ctl.append(pn.rewrite(changed('"name": "~ Not a mod source: try D1 Mod. Plugin visual effect (Value Meter)"',
                              '"name": "Value Meter"')) == text)                           # a marked name lost (lpos)
ctl.append(pn.rewrite(changed('"name": "+ D2 Mod"', '"name": "D2 Mod"')) == text)
try:
    pn.warning_name("lpos", "Value, Meter")
    ctl.append(False)
except SystemExit:
    ctl.append(True)
try:
    pn.rewrite(changed('"key": "d1_mod"', '"key": "d1_modx"'))
    ctl.append(False)
except SystemExit:
    ctl.append(True)
check("fail controls of the names: the form refuses a warning that is not first and one with no marker; the rule puts "
      "back a wrong destination, an old name with its flag, a lost marker, a lost warning name and an output's old name; "
      "it refuses a comma and a wrong count (%s)" % "".join("y" if c else "N" for c in ctl), all(ctl))

# fail controls of 0.4.3 (T1.5, T1.1, T1.2, T1.6)
_lines = lock.split(b"\n")
with_new = b"\n".join(_lines[:599] + [b"x_new"] + _lines[599:])
ctl = [
    not old_order_kept(b"\n".join(_lines[:10] + [_lines[11], _lines[10]] + _lines[12:])),   # two keys swapped
    not old_order_kept(b"\n".join(_lines[:300] + [b"d1_lane_a"] + _lines[300:])),         # a key inserted at 300
    old_order_kept(with_new) and hashlib.sha256(with_new).hexdigest() != LOCK_SHA,         # appended: kept, LOCK_SHA moves
]
_old = REMOVED_043
_l042 = [k for k in lock.decode().split("\n")[:599]]   # 0.4.3's 599 (0.5 appends after them)
for _i, _k in _old:
    _l042.insert(_i, _k)
lock042 = "".join(k + "\n" for k in _l042).encode()
ctl.append(hashlib.sha256(lock042).hexdigest() == LOCK042_SHA and not old_order_kept(lock042))   # 0.4.2's lock fails
ctl.append(not removed_exactly(b"\n".join(l for l in _lines if l != b"d1_depth")))               # an 83rd key removed
for planted in ({"key": "d1_chan", "name": "D1 Channel", "min": 1, "max": 16, "default": 1, "display": "int"},
                {"key": "lf_01", "name": "~ Not a mod source: try D1 Mod. Plugin visual effect (Fill 01)",
                 "min": 0, "max": 1, "default": 0, "live": True, "automatable": False}):
    pl = params[:16] + [planted] + params[16:]
    ctl.append(not counts_ok(pl))
    ctl.append(not none_removed(pl))
pl = copy.deepcopy(params)
next(p for p in pl if p["key"] == "d2_lane_b")["default"] = "Off"
ctl.append(not defaults_ok(pl))
check("fail controls of 0.4.3: a lock with two keys swapped or a key inserted at 300 fails the order check, one "
      "appended at the end passes it and fails LOCK_SHA; 0.4.2's lock (681 lines) fails the order check; a lock with an "
      "83rd key removed fails the REMOVED_043 check; a params.json with d1_chan or lf_01 planted back fails the counts "
      "and the removed-key check; d2_lane_b with default Off fails the pad defaults (%s)" %
      "".join("y" if c else "N" for c in ctl), all(ctl) and len(ctl) == 10)


# 4. after a build: the header, layout.conf, and the page's own labels
def removed_in_header(h):
    """T2.1: the removed keys that build/params.h names."""
    return sorted(REMOVED_KEYS & set(re.findall(r'"([a-z0-9_]+)"', h)))


def removed_in_layout(lay):
    """T2.1: the removed keys that a key=, get= or when= of layout.conf (or a qlinks line) names."""
    found = set()
    for m in re.finditer(r'\b(?:key|get|when)="?([^ "\n]+)', lay):
        found |= {v.split(":")[0] for v in m.group(1).split(",")}
    for m in re.finditer(r'^qlinks "[^"]*" = (.*)$', lay, re.M):
        found |= set(m.group(1).split(","))
    return sorted(REMOVED_KEYS & found)


def tui_defs(tui):
    return {d["key"]: d["value"] for d in tui["pageData"]["componentDefinitions"]["localComponentDefinitions"]}


def tui_bindings(tui):
    """(definition key, component name, N) for each "Parameter N" binding of the built TUI.json."""
    out = []
    for dk, v in tui_defs(tui).items():
        for c in v["componentsData"]:
            for m in c.get("handle remapping", {}).get("map", []):
                mm = re.fullmatch(r"Parameter (\d+)", m["value"])
                if mm:
                    out.append((dk, c["componentData"]["name"], int(mm.group(1))))
    return out


def tui_removed(tui):
    """T2.1: the faults of the built skin: a component named after a removed key, a binding at 599 or above, and a
    component named after a parameter that is bound to another one (a component whose name is no key, a label such as
    "TABLE", is not checked by name)."""
    bad = []
    for v in tui_defs(tui).values():
        for c in v["componentsData"]:
            if c["componentData"]["name"] in REMOVED_KEYS:
                bad.append("component %s" % c["componentData"]["name"])
    for dk, name, n in tui_bindings(tui):
        if n >= len(keys):
            bad.append("%s Parameter %d" % (name, n))
        elif (name in REMOVED_KEYS or name in keys) and keys[n] != name:
            bad.append("%s bound to %s" % (name, keys[n]))
    return bad


def strip_pixels(skin_dir, defs, dtype):
    """The pixels of the film strip of a meter definition."""
    from PIL import Image
    d = defs[dtype]["componentsData"][0]["componentData"]["data"]
    return Image.open(os.path.join(skin_dir, d["filmStrip"])).convert("RGBA").tobytes()


def wave_strips_ok(skin_dir, tui):
    """T2.4: on Dest n the 64 columns dN_t01 .. dN_t64 use one strip, and it is skin/art/col_n.png by pixel."""
    from PIL import Image
    defs = tui_defs(tui)
    bad = []
    for n in range(1, 5):
        types = {c["componentData"]["type"] for c in defs["DEST|Dest %d" % n]["componentsData"]
                 if re.fullmatch(r"d%d_t\d\d" % n, c["componentData"]["name"])}
        want = Image.open(os.path.join(HERE, "skin", "art", "col_%d.png" % n)).convert("RGBA").tobytes()
        if len(types) != 1 or strip_pixels(skin_dir, defs, next(iter(types))) != want:
            bad.append("Dest %d: %s" % (n, sorted(types)))
    return bad


def label_offset(im, shadow, on):
    """0.4.7 (the owner, S2.2 items 1 and 2): where a key's label sits against its box, in a built picture of a key drawn
    by make_skin.py's qbutton(). The box is the picture less the shadow, at the top left (off) or the bottom right (on,
    pressed). The label is the pixels that differ from the box's fill, 7 px inside the box. Returns (dx, dy) of the
    label's centre from the box's centre."""
    im = im.convert("RGB")
    w, h = im.size
    px = im.load()
    x0, y0, x1, y1 = (shadow, shadow, w, h) if on else (0, 0, w - shadow, h - shadow)
    fill = px[(x0 + x1) // 2, y0 + 8]
    xs, ys = [], []
    for y in range(y0 + 7, y1 - 7):
        for x in range(x0 + 7, x1 - 7):
            if sum(abs(a - b) for a, b in zip(px[x, y], fill)) > 120:
                xs.append(x)
                ys.append(y)
    if not xs:
        return None
    return (min(xs) + max(xs) + 1) / 2 - (x0 + x1) / 2, (min(ys) + max(ys) + 1) / 2 - (y0 + y1) / 2


def labels_centred(skin_dir, shift=0):
    """The faults of the labels of ROUTE and of the LEVEL, WAVE, OUT, QUANT keys (Dest 1 .. 4): a label more than 2 px (x, the
    italic slant) or 1 px (y) from its box's centre, or one that moves more than 1 px between off and on. shift moves
    each label down by that many px first (the fail control)."""
    from PIL import Image
    bad = []
    pics = [(f, 5) for f in glob.glob(os.path.join(skin_dir, "sh_btn_route_go_*_off.png"))]
    pics += [(f, 3) for f in glob.glob(os.path.join(skin_dir, "sh_seg_d[1-4]_view_[0-3]_off.png"))]
    if len(pics) != 17:
        return ["%d pictures of ROUTE and the view keys (want 17: 0.5.7 adds QUANT)" % len(pics)]
    for f, sh in pics:
        offs = []
        # QUANT (0.5.7): the tail of the Q lies 3 rows under the line (rows 29 .. 31 of the 0.5.7 build, the caps 16 .. 28 as
        # in OUT), so the box of its ink sits 1.5 px lower than the caps' centre
        tail = 1.5 if "_view_3_" in os.path.basename(f) else 0.0
        for on in (False, True):
            im = Image.open(f.replace("_off.png", "_on.png") if on else f).convert("RGB")
            if shift:
                w, h = im.size
                x0, y0, x1, y1 = (sh, sh, w, h) if on else (0, 0, w - sh, h - sh)
                inner = im.crop((x0 + 6, y0 + 6, x1 - 6, y1 - 6 - shift))
                im.paste(im.getpixel(((x0 + x1) // 2, y0 + 8)), (x0 + 6, y0 + 6, x1 - 6, y1 - 6))
                im.paste(inner, (x0 + 6, y0 + 6 + shift))
            offs.append(label_offset(im, sh, on))
        if None in offs or any(abs(dx) > 2 or abs(dy - tail) > 1 for dx, dy in offs) or \
                abs(offs[0][0] - offs[1][0]) > 1 or abs(offs[0][1] - offs[1][1]) > 1:
            bad.append("%s %s" % (os.path.basename(f)[:24], offs))
    return bad


# 0.4.7 (the owner, S2.2 item 4): red text only for the title of a panel or a group. These are all of them, with "EMH"
# (the maker's mark at the top right of the LFO page). A control's label (FORMAT, CC NUMBER, NRPN MSB, BEND RANGE ...) is
# black.
RED_TEXT = ("#D8281F", "#E5262B", "#B3131A")          # CAP, RED, RED_DK of make_skin.py
TITLES = {"TABLE", "POSITION", "RATE", "PHASE", "MODE", "CYCLES", "RANGE", "SHAPE", "DESTINATIONS", "LANES", "LEVEL",
          "WAVE", "CURVE", "DESTINATION", "EMH",
          # 0.5 stage 3, the panels of the LFO tab's sub-pages (boards F1 to F5)
          "TRACE", "SKEW", "SMOOTH", "STEPS", "QUANTIZE", "ON TRIGGER", "KIND", "AMOUNT", "VARIANCE", "SEED",
          # 0.5.7, the left panel of the Dest view QUANT
          "SPAN", "LEVELS",
          # 0.5.8, the panels and boxes of the TRIG tab (boards F6 and F7)
          "TRIGGER MODE", "REPEATS", "NOTES", "TRIGGER NOTE", "RESET QUANTIZE", "TRY IT", "DELAY", "FADE", "CYCLE RESET",
          "BARS",
          # 0.5.9, the panels of the MASTER tab (board F16)
          "SPREAD", "OUTPUTS NOW"}


def red_labels(svgs):
    """The red texts of the skin's pictures (name -> SVG source) that are no panel or group title: [(name, text)]."""
    bad = []
    for name, src in sorted(svgs.items()):
        for m in re.finditer(r"<text ([^>]*)>([^<]*)</text>", src):
            fill = re.search(r'fill="([^"]+)"', m.group(1))
            if fill and fill.group(1).upper() in RED_TEXT and m.group(2).strip() not in TITLES:
                bad.append((name, m.group(2)))
    return bad


def dest_panel(tui, shift=0):
    """0.4.7 (the owner, S2.2 item 3): the faults of the DESTINATION panel of view OUT on each Dest page in a built
    TUI.json: the value control (the number fields and Bend Range) starts at least 40 px right of FORMAT, ends at x 1240
    or more and inside the panel (x 1265), and each of its keys is at least 84 x 80 (0.4.6's touch targets). shift moves
    the value control's widgets by that many px first (the fail control)."""
    defs, bad = tui_defs(tui), []
    for n in range(1, 5):
        fmt, val, small = [], [], []
        for c in defs["DEST|Dest %d" % n]["componentsData"]:
            b = [int(m["value"].split()[1]) for m in c.get("handle remapping", {}).get("map", [])
                 if re.fullmatch(r"Parameter \d+", m["value"])]
            if len(b) != 1 or not keys[b[0]].startswith("d%d_" % n):
                continue
            short = keys[b[0]][3:]
            x, y, w, h = (int(v) for v in c["bounds"]["bounds"].split())
            if short == "format":
                fmt.append(x + w)
            elif short in OUTFMT_KEYS:
                val.append((x + shift, x + shift + w))
                if c["componentData"]["type"].startswith("shTrig_") and (w < 84 or h < 80):
                    small.append("%s %dx%d" % (short, w, h))
        if not fmt or not val:
            bad.append("Dest %d: FORMAT %d, value widgets %d" % (n, len(fmt), len(val)))
            continue
        gap, right = min(a for a, _ in val) - max(fmt), max(b for _, b in val)
        if gap < 40 or right < 1240 or right > 1265 or small:
            bad.append("Dest %d: margin %d, right edge %d, small keys %s" % (n, gap, right, small[:3]))
    return bad


def route_faults(svg, lay):
    """0.4.7 (the owner, S2.2 items 6 and 7): the faults of the Route sub-page: each row's ground (x 16, 395 wide) is its
    destination's fill at the same opacity, 30 % over white (0.4.6 had D3 solid WINE), and each lane's channel has a
    "CH" between its - key and its number (the readout lane_X_chan, left-aligned)."""
    fills = ["#FFAA7A", "#00EFEF", "#7A0026", "#8EE000"]   # ELECTRIC WINE (make_skin.py DEST_FILL)
    rgb = lambda c: [int(c[i:i + 2], 16) for i in (1, 3, 5)]
    bad = []
    rows = re.findall(r'<rect x="16" y="(\d+)" width="395" height="100" fill="(#[0-9A-Fa-f]{6})"/>', svg)
    if len(rows) != 4:
        return ["%d row grounds (want 4)" % len(rows)]
    for (y, g), f in zip(sorted(rows, key=lambda r: int(r[0])), fills):
        a = [(253 - c) / (253 - p) for c, p in zip(rgb(g), rgb(f)) if abs(253 - p) > 40]   # over WHITE #FDFDFD
        if not a or any(abs(x - 0.3) > 0.03 for x in a):
            bad.append("row at y %s: %s is %s of %s" % (y, g, ["%.2f" % x for x in a], f))
    chs = [float(x) for x in re.findall(r'<text x="([0-9.]+)" y="[0-9.]+"[^>]*>CH</text>', svg)]
    for ln in "abcd":
        m = {k: re.search(r"^\S+ cx=(\d+) cy=\d+ w=(\d+) .*key=lane_%s_chan%s .*$" % (ln, k), lay, re.M) for k in ("_prev", "")}
        if not all(m.values()) or "talign=left" not in m[""].group(0):
            bad.append("lane %s: no - key or no left-aligned number" % ln)
            continue
        key_r = int(m["_prev"].group(1)) + int(m["_prev"].group(2)) // 2
        num_l = int(m[""].group(1)) - int(m[""].group(2)) // 2
        if not any(key_r + 20 < x <= num_l for x in chs):
            bad.append("lane %s: no CH between x %d and %d" % (ln, key_r, num_l))
    return bad


READOUT_MARGIN = 18   # px left in a readout's box by its widest value (0.4.8): the margin of the CC readout, "102" of
                      # 102 px in 120 at tsize 60, which MPC shows (device grab, 2026-12-07); "16" with a margin of 3
                      # (0.4.7's lane channel, 43 px at tsize 36) showed as "..."


def kit_text_w():
    """The kit's own estimate of a live text's width (tools/skin_check.py text_w: Titillium at the tsize), from the copy
    of the kit that build.sh makes (build/kit)."""
    sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(HERE)), "build", "kit", "tools"))
    import skin_check
    return skin_check.text_w


def readout_fit_faults(lay, text_w, margin=READOUT_MARGIN):
    """0.4.8 (the owner's S2.2 item 7, failed on the device in 0.4.7): the readouts of whole numbers ("display": "int")
    whose box is too narrow for their widest value at their tsize with `margin` px to spare, by the kit's measure.
    Returns (faults, {key: margin} of the lane channels)."""
    pmap = {p["key"]: p for p in params}
    bad, lanes = [], {}
    for m in re.finditer(r"^readout .*?\bw=(\d+) .*?key=(\S+) .*?tsize=([\d.]+).*$", lay, re.M):
        w, k, t = int(m.group(1)), m.group(2), float(m.group(3))
        p = pmap.get(k, {})
        if p.get("display") != "int":
            continue
        widest = max((str(v) for v in range(int(p["min"]), int(p["max"]) + 1)), key=lambda v: text_w(v, t))
        left = w - text_w(widest, t)
        if re.fullmatch(r"lane_[a-d]_chan", k):
            lanes[k] = round(left, 1)
        if left < margin:
            bad.append("%s: %r is %.1f px at tsize %g in a box of %d (margin %.1f, want %d)" % (
                k, widest, text_w(widest, t), t, w, left, margin))
    return bad, lanes


def slider_strip(skin_dir, tui, key):
    """The built film strip (a PIL image) of the slider bound to key on the Dest pages, and its frame count."""
    from PIL import Image
    defs, b = tui_defs(tui), "Parameter %d" % keys.index(key)
    for v in defs.values():
        for c in v["componentsData"]:
            if any(m["value"] == b for m in c.get("handle remapping", {}).get("map", [])) and \
                    c["componentData"]["type"].startswith("shSlider_"):
                for x in defs[c["componentData"]["type"]]["componentsData"]:
                    d = x["componentData"].get("data", {})
                    if d.get("knobType") == "FilmStrip":
                        return Image.open(os.path.join(skin_dir, d["filmStrip"])).convert("RGB"), d["numFrames"]
    return None, 0


def bipolar_faults(im, n):
    """0.4.7 (the owner, S2.2 item 9): the faults of a fader strip whose 0 is at the middle: at the value 0 (the middle
    frame, the thumb over the middle) no red shows; at 3/4 of the range an ink mark crosses the well at the middle and the
    red runs from the thumb down to the middle and not below it; at 1/4 from the middle down to the thumb."""
    if im is None or n % 2 == 0:
        return ["no strip, or %d frames (want an odd count)" % n]
    w, h = im.size[0], im.size[1] // n
    red = lambda k, y: im.getpixel((w // 2, k * h + y))[0] > 200 and im.getpixel((w // 2, k * h + y))[1] < 80
    ink = lambda k, y: max(im.getpixel((12, k * h + y))) < 60
    mid, q3, q1, bad = n // 2, round(0.75 * (n - 1)), round(0.25 * (n - 1)), []
    if any(red(mid, y) for y in range(40, h - 40)):
        bad.append("value 0: red shows")
    if not ink(q3, h // 2):
        bad.append("no mark at the middle")
    if not red(q3, h // 2 - 30) or red(q3, h // 2 + 30) or red(q3, h - 40):
        bad.append("3/4: the red is not from the thumb down to the middle")
    if not red(q1, h // 2 + 30) or red(q1, h // 2 - 30):
        bad.append("1/4: the red is not from the middle down to the thumb")
    return bad


def hbipolar_faults(im, n):
    """0.5.8: bipolar_faults for a horizontal slider (FADE, -10 .. 10, the left fades in): at the value 0 no red shows; at
    3/4 of the range an ink mark crosses the well at the middle and the red runs from the middle right to the thumb and
    not left of the middle; at 1/4 from the thumb to the middle."""
    if im is None or n % 2 == 0:
        return ["no strip, or %d frames (want an odd count)" % n]
    w, h = im.size[0], im.size[1] // n
    red = lambda k, x: im.getpixel((x, k * h + h // 2))[0] > 200 and im.getpixel((x, k * h + h // 2))[1] < 80
    ink = lambda k, x: max(im.getpixel((x, k * h + 12))) < 60
    mid, q3, q1, bad = n // 2, round(0.75 * (n - 1)), round(0.25 * (n - 1)), []
    if any(red(mid, x) for x in range(40, w - 40)):
        bad.append("value 0: red shows")
    if not ink(q3, w // 2):
        bad.append("no mark at the middle")
    if not red(q3, w // 2 + 30) or red(q3, w // 2 - 30) or red(q3, 40):
        bad.append("3/4: the red is not from the middle to the thumb")
    if not red(q1, w // 2 - 30) or red(q1, w // 2 + 30):
        bad.append("1/4: the red is not from the thumb to the middle")
    return bad


def range_line_faults(skin_dir, tui, step=0):
    """0.4.7 (the owner, S2.2 item 5), edge marks since 0.4.9: the faults of the live MIN and MAX marks: every mark meter
    of the four Dest pages uses one strip of 39 frames of 232 px, and its frame k (the value k / 38) has a mark 4 px high
    whose bottom row is right above the cap of the window's bar frame 1 + k + step (skin/art/col_1.png: engine.c col_frame
    maps the value v to frame 1 + round(38 v)), so a mark sits where a clipped bar flattens, across the frame's width.
    The meter spans column rows 12 .. 243. step != 0 is the fail control."""
    from PIL import Image
    defs = tui_defs(tui)
    types = {c["componentData"]["type"] for n in range(1, 5) for c in defs["DEST|Dest %d" % n]["componentsData"]
             if c["componentData"]["type"].startswith("shMeter_") and
             any(m["value"] in ("Parameter %d" % keys.index("d%d_%s" % (n, x)) for x in ("min", "max"))
                 for m in c.get("handle remapping", {}).get("map", []))}
    if len(types) != 1:
        return ["%d strips for the marks (want 1)" % len(types)]
    d = defs[next(iter(types))]["componentsData"][0]["componentData"]["data"]
    im = Image.open(os.path.join(skin_dir, d["filmStrip"])).convert("RGBA")
    col = Image.open(os.path.join(HERE, "skin", "art", "col_1.png")).convert("RGBA")
    fr, w, h = d["numFrames"], im.size[0], im.size[1] // max(1, d["numFrames"])
    if fr != 39 or h != MARK_H:
        return ["%d frames of %d px (want 39 of %d)" % (fr, h, MARK_H)]
    bad = []
    for k in range(fr):
        rows = [y for y in range(h) if im.getpixel((w // 2, k * h + y))[3] > 128]
        if rows and any(im.getpixel((x, k * h + y))[3] <= 128 for x in (0, w - 1) for y in rows):
            bad.append("frame %d: the mark does not run the frame's width" % k)
        n = 1 + k + step
        cap = next((y for y in range(260) if 0 <= n < 40 and col.getpixel((4, n * 260 + y))[3] > 128), None)
        if not rows or rows != list(range(rows[0], rows[0] + 4)):
            bad.append("frame %d: mark rows %s (want 4 in a row)" % (k, rows[:5]))
        elif cap is None or rows[-1] + MARK_Y0 != cap - 1:
            bad.append("frame %d: mark rows %s, cap of bar frame %d at %s" % (k, rows[:5], n, cap))
    return bad


# 0.4.9 (device 2026-12-08: the cost follows the redrawn area, about 2.6 points of a core per 100 px of line width): the
# MIN and MAX values are edge marks, one meter of MARK_W px at each side of the window per value, from the window's inner
# white border (x 238) and to it (1022). make_skin.py MARK_W, MARK_X, LINE_Y0, LINE_H.
# 0.5.4 (device runs CP, M2, M2S, 2026-12-09: 4 marks cost about 5 points, 2 about 2): split marks, one per value, the
# MIN mark only at the left edge (x 238), the MAX mark only at the right edge (x 1006). make_skin.py MARK_XK.
MARK_W, MARK_X, MARK_Y0, MARK_H = 16, (238, 1006), 12, 232
MARK_XK = {"min": MARK_X[:1], "max": MARK_X[1:]}
MARK_PER_PAGE = (2, 2 * MARK_W)     # (mark meters, px of mark meters) per Dest page since 0.5.4 (0.4.9 .. 0.5.3: 4, 64)
MARK_AREA_MAX = 96          # the owner's limit of redrawn width per window: 4 marks x 24 px


def line_form_faults(tui):
    """0.5.4: the form of the live MIN and MAX marks on each Dest page. Each value is 1 meter of MARK_W px (bound to
    dN_min, dN_max): MIN at x 238, MAX ending at x 1022 (0.4.9 .. 0.5.3: 2 per value, one at each edge); a page has
    MARK_PER_PAGE (2 meters, 32 px), and the total width is MARK_AREA_MAX px or less (0.4.7: 768, 0.4.8: 1536). Returns
    (faults, (mark meters, total width) per page)."""
    defs, bad, per = tui_defs(tui), [], []
    for n in range(1, 5):
        boxes = {"min": [], "max": []}
        for c in defs["DEST|Dest %d" % n]["componentsData"]:
            if not c["componentData"]["type"].startswith("shMeter_"):
                continue
            for k in boxes:
                if any(m["value"] == "Parameter %d" % keys.index("d%d_%s" % (n, k)) for m in c.get("handle remapping", {}).get("map", [])):
                    boxes[k].append(tuple(int(v) for v in c["bounds"]["bounds"].split()))
        area = sum(b[2] for v in boxes.values() for b in v)
        per.append((sum(len(b) for b in boxes.values()), area))
        for k, b in boxes.items():
            b.sort()
            if [(x, w) for x, _, w, _ in b] != [(x, MARK_W) for x in MARK_XK[k]] or \
                    len({(y, h) for _, y, _, h in b}) != 1 or b[0][3] != MARK_H:
                bad.append("Dest %d %s: meters %s (want %d px at x %s, one row, %d high)" % (n, k, b, MARK_W, MARK_XK[k], MARK_H))
        if per[-1] != MARK_PER_PAGE:
            bad.append("Dest %d: (mark meters, px) %s (want %s)" % (n, per[-1], MARK_PER_PAGE))
        if area > MARK_AREA_MAX:
            bad.append("Dest %d: %d px of mark meters (want %d or fewer)" % (n, area, MARK_AREA_MAX))
    return bad, per


def scan_pane_handle(k):
    """the IndexedEnabling handle of when=scan_pane:<option k> (0.5.2)"""
    return "IndexedEnabling/%d/4/Parameter %d" % (k, keys.index("scan_pane"))


def scan_off_widgets(skin_dir, tui, state=0):
    """0.4.7 (the owner, S2.2 item 10a): the widgets of LFO|Scan shown while scan_on is `state`, as {parameter key:
    [(type, has actions)]}, and the faults of the grey pictures: each Mode, Cycles and Shape meter has one frame per
    option, and frame i shows the selected (dark grey, GREY_TX) key at the place of option i. Since 0.5.2 the CYCLES /
    SEED panel follows scan_pane: its widgets count with Scan `state` on the two options of that state (2 x state and
    2 x state + 1)."""
    from PIL import Image
    defs = tui_defs(tui)
    conds = {"IndexedEnabling/%d/2/Parameter %d" % (state, keys.index("scan_on")),
             scan_pane_handle(2 * state), scan_pane_handle(2 * state + 1)}
    out, bad = {}, []
    for c in defs["LFO|Scan"]["componentsData"]:
        if not conds & set(c["bounds"].get("additionalInvalidatingHandles", [])):
            continue
        b = [int(m["value"].split()[1]) for m in c.get("handle remapping", {}).get("map", [])
             if re.fullmatch(r"Parameter \d+", m["value"])]
        t = c["componentData"]["type"]
        d = defs.get(t, {})
        out.setdefault(keys[b[0]] if b else "-", []).append((t, bool(d.get("actions"))))
        if state == 0 and t.startswith("shMeter_") and b and keys[b[0]] in ("scan_mode", "scan_cycles", "scan_shape", "scan_trig"):
            nopt = len(params[b[0]]["options"])
            data = d["componentsData"][0]["componentData"]["data"]
            im = Image.open(os.path.join(skin_dir, data["filmStrip"])).convert("RGB")
            n, fw, fh = data["numFrames"], im.size[0], im.size[1] // max(1, data["numFrames"])
            if n != nopt:
                bad.append("%s: %d frames for %d options" % (keys[b[0]], n, nopt))
                continue
            kw = (fw + 2) // nopt
            for i in range(n):
                dark = [j for j in range(nopt) if im.getpixel((j * kw + 12, i * fh + 20)) == (0x9E, 0x99, 0x8F)]
                if dark != [i]:
                    bad.append("%s frame %d: the dark key at %s" % (keys[b[0]], i, dark))
    return out, bad


# 0.5 stage 2: the views of the Dest pages in the built skin (the build spec, section 1.2, host tests)
VIEW_KEYS = ({"center", "depth", "curve"}, {"phase", "pos", "rate"}, {"min", "max", "mmode", "format"},
             {"qspan", "quant_prev", "quant_next"})                       # 0.5.7: view QUANT (and dN_quant, QUANT_ON)
NVIEW, NOUTFMT, NCURVEPIC = 4, 7, 12      # the option counts of dN_view, dN_outfmt, dN_curvepic (0.5.7)
# 0.5.7: the widgets of dN_quant in view QUANT: the LEVELS readout on dN_view:3, the off-row readout of each row on its
# option Other (dN_qkeys7:7 of 8, dN_qkeys:8 of 9); the rows on dN_outfmt:5 (not Pitch Bend) and :6 (Pitch Bend)
QUANT_ON = {("view", 3, NVIEW), ("qkeys7", 7, 8), ("qkeys", 8, 9)}
QROWS = {"qkeys7": 5, "qkeys": 6}
OUTFMT_KEYS = {"cc": {1, 2}, "cc_dn10": {1, 2}, "cc_prev": {1, 2}, "cc_next": {1, 2}, "cc_up10": {1, 2},
               "cc_lsb": {2}, "cc_lsb_dn10": {2}, "cc_lsb_prev": {2}, "cc_lsb_next": {2}, "cc_lsb_up10": {2},
               "nrpn_msb": {3}, "nrpn_lsb": {3}, "bend": {4}, "bend_prev": {4}, "bend_next": {4}}
OUTFMT_KEYS.update({"nrpn_%s_%s" % (p, s): {3} for p in ("msb", "lsb") for s in ("dn10", "prev", "next", "up10")})
ALWAYS = {"on", "freeze", "view"}               # and trace, route_go, the window columns and the VALUE cells
DEST_BANK = ["center", "depth", "curve", "on", "phase", "pos", "rate", "freeze", "min", "max", "mmode"]   # the owner


def dest_views(tui):
    """The faults of the Dest views in a built TUI.json: each widget of a view shows on its when=dN_view:k only (LEVEL 0,
    WAVE 1, OUT 2, QUANT 3), each number field and Bend Range on when=dN_outfmt:k (k = format + 1), the QUANTIZE rows on
    dN_outfmt:5 and :6, the 3 widgets of dN_quant on QUANT_ON, each always-shown widget on no condition; the segments: 4
    on dN_view, 7 on dN_curve, 9 on dN_rate, 2 on dN_mmode, 4 on dN_format, 8 and 9 on the rows, 2 on dN_qspan; the
    pictures on dN_curvepic:1 .. 11 (7 curves, 4 span hints), the view captions on dN_view:0 .. 3, the HELD mark on
    dN_freeze:1. Returns (faults, the widgets that a Q-Link of the bank turns right of x 1025)."""
    defs, bad, right = tui_defs(tui), [], []
    for n in range(1, 5):
        pre = "d%d_" % n
        ix = {k: keys.index(pre + k) for k in ("view", "outfmt", "curvepic", "freeze", "qkeys", "qkeys7")}
        segs, outs, pics, caps, held, rlines, qon = {}, {}, set(), set(), 0, {}, set()
        for c in defs["DEST|Dest %d" % n]["componentsData"]:
            hs = c["bounds"].get("additionalInvalidatingHandles", [])
            when = [tuple(int(x) for x in re.fullmatch(r"IndexedEnabling/(\d+)/(\d+)/Parameter (\d+)", h).groups()) for h in hs]
            bound = [int(m["value"].split()[1]) for m in c.get("handle remapping", {}).get("map", [])
                     if re.fullmatch(r"Parameter \d+", m["value"])]
            if c["componentData"]["name"] == "Mode":
                for o, cnt, p in when:
                    if p == ix["curvepic"] and cnt == NCURVEPIC:
                        pics.add(o)
                    elif p == ix["view"] and cnt == NVIEW:
                        caps.add(o)
                    elif p == ix["freeze"] and (o, cnt) == (1, 2):
                        held += 1
                    elif ("qkeys7", o, cnt) in QUANT_ON and p == ix["qkeys7"] or ("qkeys", o, cnt) in QUANT_ON and p == ix["qkeys"]:
                        pass        # the kit's ground picture under an off-row readout (when=<row>:Other, device test of 0.5.0)
                    elif p != keys.index(pre + "outfmt"):
                        bad.append("Dest %d: a picture on %s" % (n, (o, cnt, keys[p])))
                continue
            if len(bound) != 1:
                continue
            k = keys[bound[0]]
            short = k[3:] if k.startswith(pre) else k
            if c["componentData"]["type"].startswith("shMeter_") and short in ("min", "max") and k.startswith(pre):
                rlines[short] = rlines.get(short, 0) + 1      # 0.4.7: the live MIN and MAX lines show in all views
                if when:
                    bad.append("Dest %d: a %s line on %s" % (n, short, when))
                continue
            if c["componentData"]["type"].startswith("shSeg_"):
                segs[short] = segs.get(short, 0) + 1
            x, y, w, h = (int(v) for v in c["bounds"]["bounds"].split())
            if short in DEST_BANK and k.startswith(pre) and x + w > 1025:
                right.append("Dest %d %s %s" % (n, short, c["componentData"]["name"].strip()))
            views = [v for v in range(NVIEW) if short in VIEW_KEYS[v]]
            if short == "quant" and k.startswith(pre):
                on = {(kk, o, cnt) for o, cnt, p in when for kk in ("view", "qkeys", "qkeys7") if p == ix[kk]}
                if len(when) != 1 or not on <= QUANT_ON:
                    bad.append("Dest %d: quant on %s" % (n, when))
                qon |= on
            elif short in QROWS and k.startswith(pre):
                if when != [(QROWS[short], NOUTFMT, ix["outfmt"])]:
                    bad.append("Dest %d: %s on %s (want %s_outfmt:%d)" % (n, short, when, pre, QROWS[short]))
            elif views and k.startswith(pre):
                if when != [(views[0], NVIEW, ix["view"])]:
                    bad.append("Dest %d: %s on %s (want %s_view:%d)" % (n, short, when, pre, views[0]))
            elif short in OUTFMT_KEYS and k.startswith(pre):
                if len(when) != 1 or when[0][1:] != (NOUTFMT, ix["outfmt"]) or when[0][0] not in OUTFMT_KEYS[short]:
                    bad.append("Dest %d: %s on %s (want %s_outfmt:%s)" % (n, short, when, pre, sorted(OUTFMT_KEYS[short])))
                else:
                    outs.setdefault(short, set()).add(when[0][0])
            elif when:
                bad.append("Dest %d: %s (always shown) on %s" % (n, k, when))
        want_segs = {"view": NVIEW, "curve": 7, "rate": 9, "mmode": 2, "format": 4, "qkeys7": 8, "qkeys": 9, "qspan": 2}
        if {k: segs.get(k, 0) for k in want_segs} != want_segs:
            bad.append("Dest %d: segments %s" % (n, segs))
        if outs != OUTFMT_KEYS:
            bad.append("Dest %d: number fields on %s" % (n, {k: sorted(v) for k, v in outs.items() if OUTFMT_KEYS.get(k) != v}))
        if rlines.get("min") != len(MARK_XK["min"]) or rlines.get("max") != len(MARK_XK["max"]):
            bad.append("Dest %d: MIN and MAX mark meters %s (want 1 each since 0.5.4, line_form_faults)" % (n, rlines))
        if pics != set(range(1, NCURVEPIC)) or caps != set(range(NVIEW)) or held != 1:
            bad.append("Dest %d: curve pictures %s, view captions %s, HELD %d" % (n, sorted(pics), sorted(caps), held))
        if qon != QUANT_ON:
            bad.append("Dest %d: dN_quant shows on %s (want %s)" % (n, sorted(qon), sorted(QUANT_ON)))
    return bad, right


header = os.path.join(HERE, "build", "params.h")
skins = glob.glob(os.path.join(HERE, "build", "skin", "*", "Plugin Skins", "TUI.json"))
if not os.path.exists(header) or len(skins) != 1:
    check("build/params.h and one built skin are there (run build.sh first)", False)
else:
    skin_dir = os.path.dirname(skins[0])
    with open(header) as f:
        h = f.read()
    with open(os.path.join(HERE, "layout.conf")) as f:
        layout = f.read()
    with open(skins[0]) as f:
        tui = json.load(f)
    names_h = re.findall(r'^\s*\{"([^"]+)", "((?:[^"\\]|\\.)*)"', h, re.M)
    want = [(p["key"], p["name"]) for p in params]
    check("build/params.h has the %d names of params.json in full, and PARAM_NAME_MAX 96 and PAGE_SIGNAL" % len(want),
          names_h == want and re.search(r"^#define PARAM_NAME_MAX 96$", h, re.M) is not None
          and re.search(r"^#define PAGE_SIGNAL 1$", h, re.M) is not None,
          "first difference: %r" % (next(((a, b) for a, b in zip(names_h, want) if a != b), None),))
    # T2.1
    rh, rl, rt = removed_in_header(h), removed_in_layout(layout), tui_removed(tui)
    check("no removed key is left in the build: build/params.h names %d, layout.conf %d, and the built TUI.json has %d "
          "faults (a component named after one, a binding at 599 or above, a component bound to another parameter)" % (
              len(rh), len(rl), len(rt)), not rh and not rl and not rt, (rh + rl + rt)[:6])
    defs = tui_defs(tui)
    # A definition with a Label of type "Name" draws the name of the parameter on its handle (MPC's own text).
    name_handles = {}
    for k, v in defs.items():
        for c in v["componentsData"]:
            cd = c["componentData"]
            if cd["type"] == "Label" and cd.get("data", {}).get("type") == "Name":
                name_handles.setdefault(k, []).append(cd["data"].get("handleName", "Data"))
    drawn, bound = [], set()
    for v in defs.values():
        for c in v["componentsData"]:
            handles = {m["key"]: m["value"] for m in c.get("handle remapping", {}).get("map", [])}
            for val in handles.values():
                m = re.fullmatch(r"Parameter (\d+)", val)
                if m:
                    bound.add(keys[int(m.group(1))])
            for hname in name_handles.get(c["componentData"]["type"], []):
                m = re.fullmatch(r"Parameter (\d+)", handles.get(hname, ""))
                if m:
                    drawn.append(keys[int(m.group(1))])
    drawn_scr = sorted(k for k in drawn if pn.marked(k) or pn.group(k) == "output")
    on_page = sum(1 for k in bound if pn.marked(k))
    check("the page: %d marked parameters are bound to it, and no label is drawn from the name of a renamed one (%d name "
          "labels in all, %d on a marked parameter or an output)" % (on_page, len(drawn), len(drawn_scr)),
          on_page > 400 and not drawn_scr, drawn_scr[:6])
    # T2.2: MIDI Out on Route only
    i_out = keys.index("output")
    where = sorted({dk for dk, _, n in tui_bindings(tui) if n == i_out and "|" in dk})
    n_out = sum(1 for dk, _, n in tui_bindings(tui) if n == i_out and "|" in dk)
    check("MIDI Out (output) is bound once, on the Route sub-page, and on no LFO widget (%d bindings, on %s)" % (
        n_out, ", ".join(where)), n_out == 1 and where == ["DEST|Route"])
    ql = set()
    for qf in glob.glob(os.path.join(skin_dir, "Q-Links*.json")):
        with open(qf) as f:
            ql |= {keys[int(i)] for i in re.findall(r'"Q-Link \d+": (\d+)', f.read())}
    ql_scr = sorted(k for k in ql if pn.marked(k))
    check("the Q-Links: %d parameters are assigned, none of them a marked parameter (%d) or MIDI Out" % (len(ql), len(ql_scr)),
          len(ql) > 0 and not ql_scr and "output" not in ql, ql_scr[:6])
    # T2.3 and the Route sub-page (DEST's first, tab 3 sub-page 1 since 0.5.8: LFO, TRIG, DEST): the 16 pads, a column of Q-Links per lane, D1 at the
    # top. MPC numbers the Q-Links from the bottom row: Q-Link 13 is the top left, Q-Link 4 the bottom right.
    with open(os.path.join(skin_dir, "Q-Links.json")) as f:
        qmap = {(m["Tab"], m["SubTab"]): m["Q-Links"] for m in json.load(f)["Screen Mode Q-Links"]["map"]}
    lfo_q = sorted(keys[v] for v in qmap.get((1, 1), {}).values() if v >= 0)
    check("the LFO bank has 6 Q-Links and no MIDI Out: %s" % ", ".join(lfo_q),
          lfo_q == sorted(["table", "morph", "rate", "phase", "sync", "reset"]))
    # 0.5 stage 3: the LFO tab has five sub-pages, LFO, Shape, Steps, Scan, Random, with the owner's banks (O4)
    lfo_banks = {2: ["skew", "smooth", "reverse"], 3: ["steps"],
                 4: ["scan_on", "scan_mode", "scan_cycles", "scan_range", "scan_shape"], 5: ["rnd_amount", "rnd_variance"]}
    got_banks = {n: sorted(keys[v] for v in qmap.get((1, n), {}).values() if v >= 0) for n in lfo_banks}
    check("the LFO tab has 5 sub-pages (%d) and the banks Shape: Skew, Smooth, Reverse; Steps: Steps (0.5.7); Scan: as "
          "0.4.9; Random: Amount, Variance (%s)" % (sum(1 for t in qmap if t[0] == 1), "; ".join(
              "%d %s" % (n, ",".join(v)) for n, v in sorted(got_banks.items()))),
          sum(1 for t in qmap if t[0] == 1) == 5 and all(got_banks[n] == sorted(v) for n, v in lfo_banks.items()))

    # 0.5 stage 3: the page keys of the LFO tab (kit patch 05): on each of its 5 sub-pages, 5 keys on lfo_go, from the
    # left LFO, SHAPE, STEPS, SCAN, RANDOM showing sub-pages 0 .. 4. tools/check_subpages.py checks the radio groups.
    sys.path.insert(0, os.path.join(HERE, "..", "..", "tools"))
    import check_subpages as csp

    def lfo_page_keys(t):
        per, bad = {}, []
        for tb, c, value, d, nb in csp.key_buttons(t):
            if tb["fnKeyIndex"] != 0:
                continue
            par = [m["value"] for m in c["handle remapping"]["map"] if m["key"] == "Data"]
            x = int(c["bounds"]["bounds"].split()[0])
            per.setdefault(tb["fnKeySubIndex"], []).append((x, d["buttonId"] if d else -1, par))
        for sub in range(5):
            ks_ = sorted(per.get(sub, []))
            if [b for _, b, _ in ks_] != [0, 1, 2, 3, 4] or any(p_ != ["Parameter %d" % keys.index("lfo_go")] for _, _, p_ in ks_):
                bad.append("sub-page %d: %s" % (sub, [(x, b) for x, b, _ in ks_]))
        return len(per), bad
    with open(os.path.join(skin_dir, "TUI.json")) as f:
        tui_j = json.load(f)
    npk, pk_bad = lfo_page_keys(tui_j)
    planted = copy.deepcopy(tui_j)        # fail control: the SHAPE key (second from the left) shows sub-page 2
    for tb, c, value, d, nb in csp.key_buttons(planted):
        if tb["fnKeyIndex"] == 0 and d and int(c["bounds"]["bounds"].split()[0]) == 134:
            d["buttonId"] = 2
    _, pk_ctl = lfo_page_keys(planted)
    check("the LFO tab's page keys: on each of its %d sub-pages, 5 keys on lfo_go, LFO .. RANDOM from the left, show "
          "sub-pages 0 .. 4 (%d faults); fail control: the SHAPE key on sub-page 2 is caught (%d faults)" % (
              npk, len(pk_bad), len(pk_ctl)), npk == 5 and not pk_bad and len(pk_ctl) == 5, pk_bad[:3])
    # 0.5.8: the TRIG tab (tab 2): sub-pages Trigger and Timing; the Trigger bank is empty, the Timing bank is Delay and
    # Fade (the spec). On each sub-page 2 keys on trig_go, TRIGGER and TIMING from the left, show sub-pages 0 and 1.
    # Probe PK2 (2026-12-11, device): with the group of 5 MPC shows sub-page round(id / 4 x (sub-pages - 1)), so on
    # this 2-sub-page tab the TIMING key needs buttonId 4 (id 1 showed sub-page 0). Kit patch 05 sets it.
    trig_banks = {1: [], 2: ["delay", "fade"]}
    got_trig = {n: sorted(keys[v] for v in qmap.get((TRIG_TAB, n), {}).values() if v >= 0) for n in trig_banks}
    check("the TRIG tab has 2 sub-pages (%d) and the banks Trigger: none; Timing: Delay, Fade (%s)" % (
        sum(1 for t in qmap if t[0] == TRIG_TAB), "; ".join("%d %s" % (n, ",".join(v)) for n, v in sorted(got_trig.items()))),
          sum(1 for t in qmap if t[0] == TRIG_TAB) == 2 and all(got_trig[n] == sorted(v) for n, v in trig_banks.items()))

    def trig_page_keys(t):
        per, bad = {}, []
        for tb, c, value, d, nb in csp.key_buttons(t):
            if tb["fnKeyIndex"] != TRIG_TAB - 1:
                continue
            par = [m["value"] for m in c["handle remapping"]["map"] if m["key"] == "Data"]
            x = int(c["bounds"]["bounds"].split()[0])
            per.setdefault(tb["fnKeySubIndex"], []).append((x, d["buttonId"] if d else -1, par))
        for sub in range(2):
            ks_ = sorted(per.get(sub, []))
            if [b for _, b, _ in ks_] != [0, 4] or any(p_ != ["Parameter %d" % keys.index("trig_go")] for _, _, p_ in ks_):
                bad.append("sub-page %d: %s" % (sub, [(x, b) for x, b, _ in ks_]))
        return len(per), bad
    ntk, tk_bad = trig_page_keys(tui_j)
    planted = copy.deepcopy(tui_j)        # fail control: the TIMING key (the second from the left) shows sub-page 0
    for tb, c, value, d, nb in csp.key_buttons(planted):
        if tb["fnKeyIndex"] == TRIG_TAB - 1 and d and d["buttonId"] == 4:
            d["buttonId"] = 1   # the S4 fault: id 1 shows sub-page 0
    _, tk_ctl = trig_page_keys(planted)
    check("the TRIG tab's page keys: on each of its %d sub-pages, 2 keys on trig_go, TRIGGER and TIMING from the left, "
          "show sub-pages 0 and 1 with buttonId 0 and 4, probe PK2 (%d faults); fail control: the TIMING key with id 1 (run S4) is caught (%d faults)" % (
              ntk, len(tk_bad), len(tk_ctl)), ntk == 2 and not tk_bad and len(tk_ctl) == 2, tk_bad[:3])

    # 0.5.8, MIDI Learn first: every when= of the TRIG tab tests a plain control, never a key that the engine derives
    # (a derived key reports its changes to the host); fail control: a line with when=scan_pane:Seed is caught
    def trig_whens(lay):
        sec = lay.split("[tab TRIG]", 1)[1].split("\n[tab ", 1)[0]
        return [k for k in re.findall(r"\bwhen=([A-Za-z0-9_]+):", sec) if pn.group(k) != "control"], \
            sorted(set(re.findall(r"\bwhen=([A-Za-z0-9_]+):", sec)))
    tw_bad, tw_keys = trig_whens(layout)
    tw_ctl, _ = trig_whens(layout.replace("[tab TRIG]", "[tab TRIG]\nart file=x when=scan_pane:Seed", 1))
    check("the TRIG tab's when= conditions test plain controls only (%s; %d on another key); fail control: a when= on "
          "the derived scan_pane is caught (%d)" % (", ".join(tw_keys), len(tw_bad), len(tw_ctl)),
          tw_keys and not tw_bad and tw_ctl == ["scan_pane"], tw_bad[:4])
    # 0.5.9: the tab order LFO, TRIG, DEST, MASTER, SETUP; MASTER one page with the bank Level, Velocity to Level,
    # Spread, Freeze in the first column of Q-Links (slot i: Q-Link 13 - 4 i, as the Dest banks); fail controls: MASTER
    # and SETUP swapped, a swapped bank
    def tab_order(lay):
        return re.findall(r"^\[tab ([A-Z]+)\]", lay, re.M)

    def master_bank_ok(qm):
        q = {a: b for a, b in qm.get((MASTER_TAB, 1), {}).items() if b >= 0}
        want = {"Q-Link %d" % (13 - 4 * i): keys.index(k) for i, k in enumerate(("level", "vel_level", "spread", "freeze"))}
        return q == want and sum(1 for t in qm if t[0] == MASTER_TAB) == 1
    swapped = layout.replace("[tab MASTER]", "[tab XX]").replace("[tab SETUP]", "[tab MASTER]").replace("[tab XX]", "[tab SETUP]")
    qbad = copy.deepcopy(qmap)
    if (MASTER_TAB, 1) in qbad:
        qbad[(MASTER_TAB, 1)]["Q-Link 13"], qbad[(MASTER_TAB, 1)]["Q-Link 9"] = \
            qbad[(MASTER_TAB, 1)]["Q-Link 9"], qbad[(MASTER_TAB, 1)]["Q-Link 13"]
    check("0.5.9: the tabs are %s (want %s); MASTER (tab %d) is one page with the bank Level, Velocity to Level, Spread, "
          "Freeze on Q-Links 13, 9, 5, 1 (%s); SETUP is tab %d (%d sub-page)" % (
              ", ".join(tab_order(layout)), ", ".join(TAB_ORDER), MASTER_TAB, master_bank_ok(qmap), SETUP_TAB,
              sum(1 for t in qmap if t[0] == SETUP_TAB)),
          tab_order(layout) == TAB_ORDER and master_bank_ok(qmap) and sum(1 for t in qmap if t[0] == SETUP_TAB) <= 1)
    check("0.5.9 fail controls: MASTER and SETUP swapped in layout.conf (%s) and Level and Velocity swapped in the bank (%s) "
          "are caught" % (tab_order(swapped) != TAB_ORDER, not master_bank_ok(qbad)),
          tab_order(swapped) != TAB_ORDER and not master_bank_ok(qbad))

    # 0.5.9, MIDI Learn first: on the MASTER page every when= tests an option control (never a number: the kit refuses
    # it; never a derived key), and every widget binds a control of the tab, Freeze or an output (the meters, 30 frames):
    # no screen key, so nothing new reports while the page is closed. Fail controls: when=spread:45, when=scan_pane:Seed
    # and a meter on lpos are caught.
    by_key = {q["key"]: q for q in params}

    def master_lines(lay):
        sec = lay.split("[tab MASTER]", 1)[1].split("\n[tab ", 1)[0]
        wbad = [k for k in re.findall(r"\bwhen=([A-Za-z0-9_]+):", sec)
                if pn.group(k) != "control" or "options" not in by_key[k]]
        allowed = {"level", "vel_level", "spread", "freeze"} | set(OUTPUTS)
        kbad = [k for k in re.findall(r"\bkey=([A-Za-z0-9_]+)", sec) if k not in allowed]
        mbad = [ln for ln in sec.splitlines() if ln.startswith("meter ") and re.search(r"\bkey=d[1-4]_mod\b", ln)
                and "frames=30" not in ln.split()]
        return wbad, kbad, mbad, sorted(set(re.findall(r"\bwhen=([A-Za-z0-9_]+):", sec)))
    mw, mk, mm, mwk = master_lines(layout)
    cw1, _, _, _ = master_lines(layout.replace("[tab MASTER]", "[tab MASTER]\nart file=x when=spread:45", 1))
    cw2, _, _, _ = master_lines(layout.replace("[tab MASTER]", "[tab MASTER]\nart file=x when=scan_pane:Seed", 1))
    _, ck, _, _ = master_lines(layout.replace("[tab MASTER]", "[tab MASTER]\nmeter cx=1 cy=1 w=1 h=1 key=lpos", 1))
    check("0.5.9: the MASTER page's when= test option controls only (%s; %d other), its widgets bind only Level, Velocity "
          "to Level, Spread, Freeze and the outputs (%d other), its 4 meters have 30 frames (%d other); fail controls: "
          "when=spread:45 (%s), when=scan_pane:Seed (%s) and a meter on lpos (%s) are caught" % (
              ", ".join(mwk), len(mw), len(mk), len(mm), cw1, cw2, ck),
          mwk and not mw and not mk and not mm and cw1 == ["spread"] and cw2 == ["scan_pane"] and ck == ["lpos"],
          (mw + mk + mm)[:4])

    # 0.5.9, device run S5: MPC draws a MASTER meter from getParameter of "+ Dn Mod", which holds its last value while
    # Dn is off (Mod Runner relies on it). So each meter on dN_mod shows only on when=dN_on:1, and with Dn off the well
    # shows the page's unlit segments and "off". Fail control: the D3 meter without its when= is caught.
    def master_meter_whens(lay):
        sec = lay.split("[tab MASTER]", 1)[1].split("\n[tab ", 1)[0]
        ok, bad = 0, []
        for ln in sec.splitlines():
            m = re.search(r"\bkey=(d[1-4])_mod\b", ln)
            if not (ln.startswith("meter ") and m):
                continue
            if re.findall(r"\bwhen=(\S+)", ln) == ["%s_on:1" % m.group(1)]:
                ok += 1
            else:
                bad.append(m.group(1))
        return ok, bad
    mo, mb = master_meter_whens(layout)
    no_when = "\n".join(re.sub(r" when=d3_on:1\b", "", ln) if ln.startswith("meter ") and "key=d3_mod" in ln else ln
                         for ln in layout.split("\n"))
    co, cb = master_meter_whens(no_when)
    check("0.5.9: each of the 4 MASTER meters shows only while its destination is on (%d with when=dN_on:1, %d without: "
          "%s); fail control: the D3 meter without its when= is caught (%s)" % (mo, len(mb), mb, cb),
          mo == 4 and not mb and cb == ["d3"], mb)
    route = qmap.get((DEST_TAB, 1), {})
    want_q = {"Q-Link %d" % (13 - 4 * r + c): keys.index("d%d_lane_%s" % (r + 1, "abcd"[c])) for r in range(4) for c in range(4)}
    check("the Route sub-page's Q-Links are the 16 pads, a column per lane, D1 to D4 from the top, and the DEST tab has 5 "
          "sub-pages (%d sub-pages)" % sum(1 for t in qmap if t[0] == DEST_TAB),
          all(route.get(q) == i for q, i in want_q.items()) and sum(1 for t in qmap if t[0] == DEST_TAB) == 5,
          {q: keys[v] for q, v in route.items() if v >= 0})
    # T2.4: the wave bars
    ws = wave_strips_ok(skin_dir, tui)
    check("each Dest sub-page's 64 columns use the strip of its own destination (col_n on Dest n)", not ws, ws)
    # 0.5 stage 2: the bank of each Dest page (the owner, 2026-12-07), one for the three views: the qlinks line's slots
    # 1 .. 11 are Q-Links 13, 9, 5, 1, 14, 10, 6, 2, 15, 11, 7 (a column of four each, from the top), Q-Links 12, 16, 4,
    # 8 and the fourth column are empty
    def dest_bank_ok(qm, n):
        q = qm.get((DEST_TAB, n + 1), {})
        want = {"Q-Link %d" % (13 - 4 * (i % 4) + i // 4): keys.index("d%d_%s" % (n, k)) for i, k in enumerate(DEST_BANK)}
        want.update({"Q-Link %d" % (13 - 4 * (i % 4) + i // 4): keys.index("d%d_%s" % (n, k))         # 0.5.7: slots
                     for i, k in ((12, "quant"), (13, "qspan"))})                                       # 13 and 14
        return {a: b for a, b in q.items() if b >= 0} == want
    check("each Dest sub-page's Q-Links are the owner's bank of 2026-12-07: Center, Depth, Curve, On; Phase, Position, "
          "Rate, Freeze; Min, Max, Min/Max Mode; and of 2026-12-09: Quantize, Quantize Span in the fourth column's top "
          "two (slots 13 and 14 of the qlinks line), the other two empty (Dest 1: %s)" % ", ".join(
              "%s %s" % (a, keys[b]) for a, b in sorted(qmap.get((DEST_TAB, 2), {}).items(), key=lambda x: int(x[0].split()[1]))
              if b >= 0), all(dest_bank_ok(qmap, n) for n in range(1, 5)))
    vb, vr = dest_views(tui)
    check("the Dest views (spec 1.2, 0.5.7): LEVEL on dN_view:0, WAVE on :1, OUT on :2, QUANT on :3, the number fields on "
          "dN_outfmt:1 .. 3 and Bend Range on :4, the QUANTIZE rows on :5 and :6, Quantize's readouts on view QUANT and on "
          "each row's Other, the window, ON, FREEZE and the header on no condition; 4 view keys, 7 CURVE, 9 RATE, 2 "
          "CLIP/SCALE, 4 FORMAT, 8 and 9 QUANTIZE and 2 SPAN segments; 7 curve pictures and 4 span hints on dN_curvepic:1 "
          ".. 11, the captions of each view and the HELD mark on dN_freeze:1, 1 MIN and 1 MAX mark meter (0.5.4) (%d "
          "faults)" % len(vb), not vb, vb[:6])
    print("info the bank's widgets right of x 1025 (a report, not a failure; the boards put them there): %s" % ", ".join(
        sorted({r.split(" ", 2)[2] for r in vr})))
    # fail controls of stage 2: Dest 2's PHASE fader (view WAVE) on d2_view:0; one curve picture of Dest 3 lost; Dest 4's
    # bank with Min and Max swapped
    t4 = copy.deepcopy(tui)
    d4 = tui_defs(t4)
    ph = "Parameter %d" % keys.index("d2_phase")
    c = next(c for c in d4["DEST|Dest 2"]["componentsData"] if any(m["value"] == ph for m in c["handle remapping"]["map"]))
    c["bounds"]["additionalInvalidatingHandles"] = ["IndexedEnabling/0/%d/Parameter %d" % (NVIEW, keys.index("d2_view"))]
    t5 = copy.deepcopy(tui)
    d5 = tui_defs(t5)["DEST|Dest 3"]["componentsData"]
    cp = "IndexedEnabling/5/%d/Parameter %d" % (NCURVEPIC, keys.index("d3_curvepic"))
    d5.remove(next(c for c in d5 if cp in c["bounds"].get("additionalInvalidatingHandles", [])))
    q6 = copy.deepcopy(qmap)
    q6[(DEST_TAB, 5)]["Q-Link 15"], q6[(DEST_TAB, 5)]["Q-Link 11"] = q6[(DEST_TAB, 5)]["Q-Link 11"], q6[(DEST_TAB, 5)]["Q-Link 15"]
    ctl = [bool(dest_views(t4)[0]), bool(dest_views(t5)[0]), not dest_bank_ok(q6, 4)]
    check("fail controls of the Dest views: Dest 2's PHASE fader on d2_view:0, Dest 3 without its +25 picture, and Dest 4's "
          "bank with Min and Max swapped are each caught (%s)" % "".join("y" if c else "N" for c in ctl), all(ctl))

    # 0.4.7: the DESTINATION panel: a margin after FORMAT, the value control over the panel's width; fail control: the
    # same widgets 40 px to the left (about where 0.4.6 had them)
    dp, dp_ctl = dest_panel(tui), dest_panel(tui, shift=-40)
    check("the DESTINATION panel of view OUT: the number fields and Bend Range start 40 px or more right of FORMAT, end at "
          "x 1240 .. 1265, keys at least 84 x 80 (%d faults); fail control: the same 40 px to the left is caught on %d of 4"
          % (len(dp), len(dp_ctl)), not dp and len(dp_ctl) == 4, dp[:4])

    # 0.4.7: the Route rows at one opacity and the CH of each lane; fail controls: D3's row solid WINE (0.4.6), and the
    # CH of lane C gone
    with open(os.path.join(HERE, "skin", "art", "page_route.svg")) as fh:
        rsvg = fh.read()
    rf = route_faults(rsvg, layout)
    i_c = [m.start() for m in re.finditer(r"<text [^>]*>CH</text>", rsvg)]
    rc1 = route_faults(rsvg.replace('fill="#D6B1BC"', 'fill="#7A0026"'), layout)
    rc2 = route_faults(rsvg[:i_c[2]] + rsvg[i_c[2]:].replace(">CH</text>", "></text>", 1), layout) if len(i_c) == 4 else []
    check("Route: the four row grounds are each destination's fill at 30 %%, and each lane shows \"CH\" between its - key "
          "and its number (%d faults); fail controls: D3 solid WINE (%d fault), lane C without CH (%d fault)" % (
              len(rf), len(rc1), len(rc2)), not rf and len(rc1) == 1 and len(rc2) == 1, rf[:4])

    # 0.4.8: each readout of a whole number has room for its widest value ("16" for a lane's channel: 0.4.7 showed
    # "CH ..." on the device) with READOUT_MARGIN px to spare, by the kit's text measure; fail controls: 0.4.7's lane
    # B readout (43 px at tsize 36) and one 4 px narrower than now are caught
    tw = kit_text_w()
    rf8, lane_m = readout_fit_faults(layout, tw)
    lb = re.search(r"^readout .*key=lane_b_chan .*$", layout, re.M).group(0)
    rf8_c1, _ = readout_fit_faults(layout.replace(lb, re.sub(r"tsize=\S+", "tsize=36", re.sub(r"\bw=\d+", "w=43", lb))), tw)
    rf8_c2, _ = readout_fit_faults(layout.replace(lb, re.sub(r"\bw=(\d+)", lambda m: "w=%d" % (int(m.group(1)) - 4), lb)), tw)
    check("the readouts of whole numbers fit their widest value with %d px to spare by the kit's measure (%d faults; the "
          "lane channels' margin for \"16\": %s px); fail controls: 0.4.7's lane B box (43 px, tsize 36) is caught (%d), "
          "lane B 4 px narrower is caught (%d)" % (READOUT_MARGIN, len(rf8), sorted(set(lane_m.values())), len(rf8_c1),
                                                    len(rf8_c2)),
          not rf8 and len(lane_m) == 4 and len(rf8_c1) == 1 and len(rf8_c2) == 1, rf8[:4])

    # 0.4.7: the sliders of -X .. X (0 at the middle) show the zero point: each uses the bipolar strip in layout.conf, and
    # the built strip of each Dest page's Depth and Position draws the mark and fills from the middle; fail control: the
    # strip of Center (a plain fader, filled from the bottom) is caught
    pmap = {p["key"]: p for p in params}
    # 0.5.8: FADE (-10 .. 10) is a horizontal one, its strip slider_bi_ (hbipolar_faults)
    sl = [(k, rest) for _, k, rest in re.findall(r"^slider_([hv]) .*?key=(\S+)(.*)$", layout, re.M)]
    hor = {k for d, k, _ in re.findall(r"^slider_([hv]) .*?key=(\S+)(.*)$", layout, re.M) if d == "h"}
    bip = sorted({k for k, _ in sl if pmap[k].get("min", 0) < 0 and pmap[k].get("min") == -pmap[k].get("max", 0)})
    no_strip = sorted({k for k, rest in sl if k in bip and "strip=skin/art/%s_bi_" % ("slider" if k in hor else "fader")
                       not in rest})
    other = sorted({k for k, rest in sl if k not in bip and ("fader_bi_" in rest or "slider_bi_" in rest)})
    bf = {k: (hbipolar_faults if k in hor else bipolar_faults)(*slider_strip(skin_dir, tui, k)) for k in bip}
    bf_ctl = bipolar_faults(*slider_strip(skin_dir, tui, "d1_center"))
    check("the sliders with 0 at the middle (%d: %s) use the bipolar strip (%d without it, %d others with it), and its "
          "built frames show the zero mark and fill from the middle (%d faults); fail control: Center's plain strip is "
          "caught (%d faults)" % (len(bip), ", ".join(bip), len(no_strip), len(other), sum(len(v) for v in bf.values()),
                                  len(bf_ctl)),
          len(bip) == 9 and not no_strip and not other and not any(bf.values()) and len(bf_ctl) >= 2,   # 0.5.8: + FADE
          (no_strip + other + [(k, v) for k, v in bf.items() if v])[:4])

    # 0.5.4: each value is 1 edge mark of 16 px, MIN at x 238 and MAX at x 1006, (2 meters, 32 px) per window; fail
    # controls: 0.4.8's full line (one 768 px meter at x 246 per value), 0.4.7's dashes (8 of 48 px per value) and the
    # 4 marks of 0.4.9 .. 0.5.3 (each value at both edges) are caught on all 4 pages
    lff, lper = line_form_faults(tui)

    def mark_control(form):
        """the built TUI with each value's mark meter replaced by the meters of form [(x, w)], at the mark's row"""
        t = copy.deepcopy(tui)
        for n in range(1, 5):
            page = tui_defs(t)["DEST|Dest %d" % n]["componentsData"]
            marks = [c for c in page if c["componentData"]["type"].startswith("shMeter_") and
                     [int(v) for v in c["bounds"]["bounds"].split()][2::-2] in ([MARK_W, x] for x in MARK_X)]
            for c in marks:
                by, bh = (int(v) for v in c["bounds"]["bounds"].split()[1::2])
                for x, w in form:
                    d = copy.deepcopy(c)
                    d["bounds"]["bounds"] = "%d %d %d %d" % (x, by, w, bh)
                    page.append(d)
            # the built marks go (by identity: the 4-mark form puts new meters at the same x)
            page[:] = [c for c in page if not any(c is m for m in marks)]
        f, p = line_form_faults(t)
        return len({x[:6] for x in f}), p, t
    full_c, full_p, _ = mark_control([(246, 768)])                              # 0.4.8
    dash_c, dash_p, _ = mark_control([(270 + 96 * i, 48) for i in range(8)])    # 0.4.7
    four_c, four_p, four_t = mark_control([(x, MARK_W) for x in MARK_X])        # 0.4.9 .. 0.5.3
    four_v = len({x[:6] for x in dest_views(four_t)[0] if "mark meters" in x})  # and the Dest views mark count
    check("the live MIN and MAX edge marks (0.5.4): one meter of %d px per value, MIN at x %s and MAX at x %s, (mark "
          "meters, px) per Dest page %s (want %s), at most %d px (%d faults); fail controls: 0.4.8's full line %s caught on "
          "%d of 4 pages, 0.4.7's dashes %s on %d, the 4 marks of 0.4.9 .. 0.5.3 %s on %d (the Dest views count on %d)"
          % (MARK_W, MARK_XK["min"][0], MARK_XK["max"][0], lper, MARK_PER_PAGE, MARK_AREA_MAX, len(lff), full_p[0], full_c,
             dash_p[0], dash_c, four_p[0], four_c, four_v),
          not lff and lper == [MARK_PER_PAGE] * 4 and full_c == 4 and dash_c == 4 and four_c == 4 and four_v == 4, lff[:4])

    # 0.4.7: the live MIN and MAX lines (edge marks since 0.4.9, bound to dN_min and dN_max, in all views: dest_views above);
    # the fixed lines at 0 and 100 % and their MAX and MIN words are gone; fail control: the marks one bar step higher
    rlf, rlf_ctl = range_line_faults(skin_dir, tui), range_line_faults(skin_dir, tui, step=1)
    with open(os.path.join(HERE, "skin", "art", "page_dest.svg")) as fh:
        pdest = fh.read()
    fixed = re.findall(r">(MAX|MIN)</text>|<rect x=\"246\" y=\"(?:91|326)\"", pdest)
    check("the live MIN and MAX marks: one strip of 39 frames, frame k a 4 px mark right above the cap of bar frame 1 + k "
          "(%d faults), no fixed MAX or MIN line or word in the window (%d); fail control: the marks one bar step off are "
          "caught (%d of 39)"
          % (len(rlf), len(fixed), len(rlf_ctl)), not rlf and not fixed and len(rlf_ctl) >= 38, rlf[:3])

    # 0.4.7: while Scan is off its grey Mode, Cycles, Range and Shape are pictures, not inputs: no widget shown on
    # scan_on:0 has an action (a tap or a Q-Link); each is a meter (Range also its value text); fail control: the same
    # test on scan_on:1 finds the live keys and slider as inputs
    so, so_bad = scan_off_widgets(skin_dir, tui, 0)
    so_ctl, _ = scan_off_widgets(skin_dir, tui, 1)
    inputs = sorted({k for k, v in so.items() for t, act in v if act})
    kinds = {k: sorted(t.split("_")[0] for t, _ in v) for k, v in so.items() if k != "-"}   # "-": the grey row's art
    want = {"scan_mode": ["shMeter"], "scan_cycles": ["shMeter"], "scan_shape": ["shMeter"], "scan_trig": ["shMeter"],
            "scan_range": ["shMeter", "shReadout"],       # 0.5 stage 3: ON TRIGGER grey too (U 94)
            "scan_seed": ["shReadout"]}                   # 0.5.2: the grey SEED (its keys are in the picture)
    ctl_inputs = sum(act for v in so_ctl.values() for _, act in v)
    check("Scan off: the grey Mode, Cycles, Range, Shape, On Trigger and Seed are display-only (%d inputs on scan_on:0: %s; widgets %s), "
          "each option meter shows its option (%d faults); fail control: scan_on:1 has %d inputs" % (
              len(inputs), ", ".join(inputs) or "none", {k: "+".join(v) for k, v in sorted(kinds.items())}, len(so_bad),
              ctl_inputs), not inputs and kinds == want and not so_bad and ctl_inputs == 16, so_bad[:4])   # 3 + 6 + 2 + 2 + 1 + 2

    # 0.5.2: the CYCLES / SEED panel of the Scan sub-page on scan_pane (Scan x 2 + Mode RANDOM): the SEED stepper (its
    # - and + keys and its readout) only on Seed, its grey readout only on Grey-Seed, the CYCLES keys only on Cycles and
    # their grey picture only on Grey-Cycles, and no Scan Seed widget on any other condition. So the stepper shows only
    # in Mode RANDOM. Fail control: a TUI.json with the stepper's keys moved to Cycles is caught.
    def pane_widgets(t_):
        per, stray = {k: set() for k in range(4)}, []
        hs = {scan_pane_handle(k): k for k in range(4)}
        for c in tui_defs(t_)["LFO|Scan"]["componentsData"]:
            b = [int(m["value"].split()[1]) for m in c.get("handle remapping", {}).get("map", [])
                 if re.fullmatch(r"Parameter \d+", m["value"])]
            on = [hs[h] for h in c["bounds"].get("additionalInvalidatingHandles", []) if h in hs]
            for k in on:
                per[k].update((keys[x], c["componentData"]["type"].split("_")[0]) for x in b)
            if not on and any(keys[x].startswith("scan_seed") or keys[x] == "scan_cycles" for x in b):
                stray.append(c["componentData"]["name"])
        return per, stray
    pw, pstray = pane_widgets(tui)
    pane_keys = {k: sorted({x for x, _ in v}) for k, v in pw.items()}
    pane_want = {0: ["scan_cycles"], 1: ["scan_seed"], 2: ["scan_cycles"], 3: ["scan_seed", "scan_seed_next", "scan_seed_prev"]}
    t5 = copy.deepcopy(tui)
    for c in tui_defs(t5)["LFO|Scan"]["componentsData"]:
        hl = c["bounds"].get("additionalInvalidatingHandles", [])
        if scan_pane_handle(3) in hl and any(m["value"] == "Parameter %d" % keys.index("scan_seed_prev")
                                             for m in c.get("handle remapping", {}).get("map", [])):
            c["bounds"]["additionalInvalidatingHandles"] = [scan_pane_handle(2) if h == scan_pane_handle(3) else h for h in hl]
    pw5, _ = pane_widgets(t5)
    check("0.5.2 Scan page: the SEED stepper only in Mode RANDOM (scan_pane): %s; no Scan Seed or Cycles widget off "
          "scan_pane (%d: %s); fail control: the - key moved to Cycles is caught (%s)" % (
              "; ".join("%d %s" % (k, ",".join(v)) for k, v in sorted(pane_keys.items())), len(pstray), pstray[:3],
              "scan_seed_prev" in {x for x, _ in pw5[2]}),
          pane_keys == pane_want and not pstray and "scan_seed_prev" in {x for x, _ in pw5[2]}
          and {x for x, _ in pw5[2]} != set(pane_want[2]))

    # 0.4.7: red only for panel and group titles, on every page; fail control: CC NUMBER in red is caught
    svgs = {}
    for f in glob.glob(os.path.join(HERE, "skin", "art", "*.svg")):
        with open(f) as fh:
            svgs[os.path.basename(f)] = fh.read()
    rl = red_labels(svgs)
    planted = dict(svgs, **{"cap_cc.svg": svgs.get("cap_cc.svg", "").replace('fill="#15171C"', 'fill="#D8281F"', 1)})
    titles = sorted({m for src in svgs.values() for m in re.findall(r'fill="#D8281F"[^>]*>([^<]*)</text>', src)})
    check("red text is only the title of a panel or a group, on every page (%d red texts: %s; %d others); fail control: "
          "CC NUMBER in red is caught (%s)" % (len(titles), ", ".join(titles), len(rl), red_labels(planted)),
          not rl and len(svgs) > 50 and red_labels(planted) == [("cap_cc.svg", "CC NUMBER")], rl[:6])

    # 0.4.7: the labels of ROUTE and of the view keys sit in the middle of their box, off and on (skin.css moves each
    # label with its box); fail control: the same pictures with each label 2 px lower
    lc, lc_ctl = labels_centred(skin_dir), labels_centred(skin_dir, shift=2)
    check("the labels of ROUTE and of the LEVEL, WAVE, OUT, QUANT keys are centred in their box, off and on (%d faults); fail "
          "control: each label 2 px lower is caught (%d of 17)" % (len(lc), len(lc_ctl)), not lc and len(lc_ctl) == 17,
          lc[:4])

    # the Dest ON pads (spec 2.2): the on picture in the destination's fill; one off picture for the pads without a
    # ring, and D3's ring shows on its off picture (so it is a picture of its own)
    def pad_pics(n, page=None):
        from PIL import Image
        b = "Parameter %d" % keys.index("d%d_on" % n)
        c = next(c for c in defs[page or "DEST|Dest %d" % n]["componentsData"]
                 if any(m["value"] == b for m in c.get("handle remapping", {}).get("map", [])))
        d = next(x["componentData"]["data"] for x in defs[c["componentData"]["type"]]["componentsData"]
                 if x["componentData"]["type"] == "Button")
        imgs = [d["offImage"], d["onImage"]]
        return [Image.open(os.path.join(skin_dir, x)).convert("RGB") for x in imgs], imgs
    fills = ["#FFAA7A", "#00EFEF", "#7A0026", "#8EE000"]   # ELECTRIC WINE: PEACH, SURF, WINE, LIME (make_skin.py)
    pics = {n: pad_pics(n) for n in range(1, 5)}
    offs = {n: next(im for im, name in zip(*pics[n]) if name.endswith("_off.png")) for n in pics}
    ons = {n: next(im for im, name in zip(*pics[n]) if name.endswith("_on.png")) for n in pics}
    lit = all(ons[n].getpixel((30, 30)) == tuple(int(fills[n - 1][i:i + 2], 16) for i in (1, 3, 5)) for n in ons)
    same = offs[1].tobytes() == offs[2].tobytes() == offs[4].tobytes()
    ring = offs[3].tobytes() != offs[1].tobytes()
    red = (0xE5, 0x26, 0x2B)                                # RED of make_skin.py
    route_red = all(pad_pics(n, "DEST|Route")[0][1].getpixel((30, 30)) == red for n in range(1, 5))
    check("the Dest ON pads: lit in the destination's fill (%s), the off pictures of D1, D2 and D4 alike (%s), D3's "
          "white ring shows on its off picture (%s); the ON keys of Route stay red (%s, the owner's decision of "
          "2026-12-06)" % (lit, same, ring, route_red), lit and same and ring and route_red)

    # fail controls of T2
    ctl = [bool(removed_in_header(h.replace('{"d1_cc",', '{"d1_chan", "D1 Channel"},\n  {"d1_cc",', 1)))]
    t2 = copy.deepcopy(tui)
    tui_defs(t2)  # the same objects as in t2
    route_def = next(d["value"] for d in t2["pageData"]["componentDefinitions"]["localComponentDefinitions"]
                     if d["key"] == "DEST|Route")
    planted = copy.deepcopy(route_def["componentsData"][-1])
    planted["componentData"]["name"] = "d1_lanes"
    planted["handle remapping"] = {"version": 1, "map": [{"key": "Data", "value": "Parameter 594"}]}
    route_def["componentsData"].append(planted)
    ctl.append(bool(tui_removed(t2)))
    t3 = copy.deepcopy(tui)
    dd = {d["key"]: d["value"] for d in t3["pageData"]["componentDefinitions"]["localComponentDefinitions"]}
    ty = {}
    for n in (1, 2):
        ty[n] = next(c["componentData"]["type"] for c in dd["DEST|Dest %d" % n]["componentsData"]
                     if c["componentData"]["name"] == "d%d_t01" % n)
    for n, other in ((1, 2), (2, 1)):
        for c in dd["DEST|Dest %d" % n]["componentsData"]:
            if re.fullmatch(r"d%d_t\d\d" % n, c["componentData"]["name"]):
                c["componentData"]["type"] = ty[other]
    ctl.append(bool(wave_strips_ok(skin_dir, t3)))
    ctl.append(bool(removed_in_layout(layout + "\nreadout cx=1 cy=1 label=\"\" key=d1_chan banks=\"Dest 1\"\n")))
    check("fail controls of the skin: a params.h with a d1_chan line, a TUI.json with a component d1_lanes on Parameter "
          "594, a TUI.json with the strips of Dest 1 and Dest 2 swapped, and a layout.conf with a d1_chan readout are each "
          "caught (%s)" % "".join("y" if c else "N" for c in ctl), all(ctl))

print("%s" % ("PASSED" if not fails else "FAILED"))
sys.exit(1 if fails else 0)
