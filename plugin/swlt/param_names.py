#!/usr/bin/env python3
"""The names of Super Wavetable LFO Turbo's parameters: one rule, applied to params.json.

The plugin has 727 parameters in three groups:
  - 4 outputs, "+ D1 Mod" to "+ D4 Mod" (keys d1_mod .. d4_mod): the values that a router reads. The "+ " in front
    sorts them before every letter and digit in a host that sorts names (the owner's decision, 2026-12-01).
  - 138 controls: the global settings (with the 4 lane channels of the Route sub-page, 0.4.0, Freeze and Scan On
    Trigger of 0.5, the 10 of 0.5 stage 3: Reverse, Skew, Smooth, Steps, the 6 of Random, Scan Seed of 0.5.2, and the 9
    of the TRIG tab of 0.5.8: Repeats, Trigger Notes, Trigger Note, Reset Quantize, Delay, Fade, Cycle Reset, Bars, Delay
    Mode, and the 3 of the MASTER tab of 0.5.9: Level, Velocity to Level, Spread) and the 23 settings of each destination that a user sets on purpose (with its 4 Route pads, one per lane, the 9
    of 0.5: Min, Max, Curve, Phase, Position, Rate, Freeze, Bend Range, Min/Max Mode, and Quantize and Quantize Span of
    0.5.7).
  - 585 screen parameters: all others. They exist for the plugin's own page. Most of them move by themselves, so MPC's
    MIDI Learn and a router's "heard" list pick them up before the real outputs. 0.5 stage 2 adds 20: the view of each
    Dest page (dN_view), the two keys the engine derives from it for the panels with two conditions (dN_outfmt,
    dN_curvepic) and the Bend Range step keys. 0.5 stage 3 adds 11: the step keys of Steps, Quantize, Random Steps and
    Seed, the LFO tab's page key (lfo_go) and the hidden option lists of the direct keys (steps_keys, quant_keys).
    0.5.2 adds Scan Seed (a control), its two step keys and the key the engine derives from Scan and Scan Mode for the
    panel of the Scan sub-page with two conditions (scan_pane).
    0.5.7 moves Quantize and Quantize Span to each destination (dN_quant, dN_qspan: controls) and adds 4 screen keys for
    each destination: the step keys of its Quantize and the two hidden rows of its direct keys, with and without SEMI
    (dN_qkeys, dN_qkeys7). The global Quantize and Quantize Span (quantize, qspan) are retired settings now: hidden from
    the page and from MPC's lists, kept so that old projects and their automation still load.
    0.5.8 adds 7 screen keys for the TRIG tab: the step keys of Repeats and of Trigger Note (-10, -1, +1, +10) and the
    tab's page key (trig_go).
    0.5.9 adds no screen key: the MASTER page's meters show the outputs, and its Spread text and dials show Spread.

A screen parameter gets a warning name that points to the right output (the owner's decisions,
2026-12-01):

    ~ Not a mod source: try D<n> Mod. <reason> (<old name>)

The marker "~ " (a tilde and a space) in front hides the parameter in Mod Runner's lists, and any plugin can use it the
same way. <n> is the parameter's destination (d2_t17 gives D2), or 1 when it has none. The warning comes first, because
MPC cuts a name after about 33 characters in one list and after about 47 in another (device test, 2026-12-01). A marked
parameter is also "automatable": false. The controls keep their names and their flags.

No key, index or order changes here: saved projects bind parameters by index, and params.lock holds the order.
Once only, 0.4.3 removed 82 keys (Dn Channel and its step keys, the lane flags dN_lanes, the unused layers lf_NN and
lptr of the playhead demo, and its Playhead Look ph_style), by the owner's decisions of 2026-12-06, and every later
index moved down.

    param_names.py            write the names and flags into params.json (a second run changes nothing)
    param_names.py --check    exit 1 if params.json does not follow the rule; it writes nothing

build.sh test runs test_params.py, which checks the result against this rule and against fixed facts of its own.
"""
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
PARAMS = os.path.join(HERE, "params.json")

NDEST = 4
OUTPUT_KEYS = ["d%d_mod" % n for n in range(1, NDEST + 1)]
GLOBAL_KEYS = ["table", "morph", "rate", "sync", "phase", "max_rate", "output", "reset", "log", "trace", "rate_band",
               "scan_on", "scan_mode", "scan_cycles", "scan_range", "scan_shape", "retrig",
               "lane_a_chan", "lane_b_chan", "lane_c_chan", "lane_d_chan",
               "freeze", "scan_trig",                                          # 0.5 stage 1 (and Quantize until 0.5.6)
               "reverse", "skew", "smooth", "steps", "rnd_mode", "rnd_kind", "rnd_amount", "rnd_variance",
               "rnd_steps", "rnd_seed",                                        # 0.5 stage 3 (and Quantize Span until 0.5.6)
               "scan_seed",                                                    # 0.5.2
               "repeats", "trig_notes", "trig_note", "reset_quant", "delay", "fade", "cycle_reset", "reset_bars",
               "delay_mode",                                                   # 0.5.8
               "level", "vel_level", "spread"]                                 # 0.5.9
DEST_KEYS = ["on", "format", "cc", "nrpn_msb", "nrpn_lsb", "depth", "center", "cc_lsb",
             "lane_a", "lane_b", "lane_c", "lane_d",
             "min", "max", "curve", "phase", "pos", "rate", "freeze", "bend", "mmode",   # 0.5 stage 1
             "quant", "qspan"]                                                          # 0.5.7
CONTROL_KEYS = GLOBAL_KEYS + ["d%d_%s" % (n, k) for n in range(1, NDEST + 1) for k in DEST_KEYS]
COUNTS = {"output": 4, "control": 138, "screen": 585}
MARKED = ("screen",)                # the group that get the marker, a warning name and "automatable": false

MARKER = "~ "                       # hides a parameter in Mod Runner's lists (a documented interface)
WARNING = MARKER + "Not a mod source: try D%d Mod."
OUTPUT_NAME = "+ D%d Mod"
# The reason texts, each with the keys it covers. The first match wins.
REASONS = [
    ("Plugin visual effect", re.compile(r"d[1-4]_t\d\d|lw_\d\d|lp_\d\d|lpos|rst_lit|d[1-4]_vc\d\d|cy_\d\d|"
                                        r"d[1-4]_(outfmt|curvepic)|scan_pane")),   # 0.5 stage 2: derived (O28 b); 0.5.2
    ("Plugin screen text", re.compile(r"cycle|port|d[1-4]_value")),
    ("Plugin screen key", re.compile(r"d[1-4]_\w+_(prev|next|dn10|up10)|lane_[a-d]_chan_(prev|next)|route_go|d[1-4]_go|"
                                     r"d[1-4]_view|"                                # 0.5 stage 2 (O28 b)
                                     r"(steps|quantize|rnd_steps|rnd_seed|scan_seed)_(prev|next)|steps_keys|quant_keys|lfo_go|"
                                     r"d[1-4]_qkeys7?|"                             # stage 3, 0.5.2, 0.5.7
                                     r"repeats_(prev|next)|trig_note_(dn10|prev|next|up10)|trig_go")),   # 0.5.8
    ("Retired setting", re.compile(r"scan|quantize|qspan")),                        # 0.3; 0.5.7
]
NAME_MAX = 80                       # characters; the build hands out up to 95 (vst.json PARAM_NAME_MAX 96, NUL included)
# A warning name, also one of before the marker (so that a run on an older params.json gives back the old name)
WARNED = re.compile(r"(?:~ )?Not a mod source: try D\d Mod\. (?:%s) \((.*)\)" % "|".join(re.escape(r) for r, _ in REASONS))


def group(key):
    """'output', 'control' or 'screen'."""
    return "output" if key in OUTPUT_KEYS else "control" if key in CONTROL_KEYS else "screen"


def marked(key):
    """True for a parameter that gets the marker, a warning name and "automatable": false."""
    return group(key) in MARKED


def destination(key):
    """The destination 1 .. 4 that a key belongs to, or 1 for a key with none."""
    m = re.match(r"d([1-%d])_" % NDEST, key)
    return int(m.group(1)) if m else 1


def reason(key):
    for text, pattern in REASONS:
        if pattern.fullmatch(key):
            return text
    raise SystemExit("param_names: no reason text for the screen parameter %r" % key)


def old_name(name):
    """The name without the warning: a warning name gives back the name inside its brackets."""
    m = WARNED.fullmatch(name)
    return m.group(1) if m else name


def warning_name(key, name):
    out = "%s %s (%s)" % (WARNING % destination(key), reason(key), old_name(name))
    if "," in out or len(out) > NAME_MAX:
        raise SystemExit("param_names: %r is not a valid name (a comma, or over %d characters)" % (out, NAME_MAX))
    return out


def apply(param):
    """One parameter of params.json as the rule wants it (a copy)."""
    p = dict(param)
    if marked(p["key"]):
        p["name"] = warning_name(p["key"], p["name"])
        p["automatable"] = False
    elif group(p["key"]) == "output":
        p["name"] = OUTPUT_NAME % destination(p["key"])
    return p


def rewrite(text):
    """params.json's text with the rule applied. A line that already follows the rule stays as it is, byte for byte."""
    out, counts = [], dict.fromkeys(COUNTS, 0)
    for line in text.split("\n"):
        body = line.strip().rstrip(",")
        if not body.startswith("{"):
            out.append(line)
            continue
        p = json.loads(body)
        counts[group(p["key"])] += 1
        q = apply(p)
        if q != p:
            line = line[:len(line) - len(line.lstrip())] + json.dumps(q) + ("," if line.rstrip().endswith(",") else "")
        out.append(line)
    if counts != COUNTS:
        raise SystemExit("param_names: the groups are %r, want %r" % (counts, COUNTS))
    return "\n".join(out)


def main(argv):
    with open(PARAMS) as f:
        text = f.read()
    new = rewrite(text)
    if "--check" in argv:
        if new != text:
            print("param_names: params.json does not follow the rule (run param_names.py)", file=sys.stderr)
            return 1
        return 0
    if new != text:
        with open(PARAMS, "w") as f:
            f.write(new)
    print("param_names: %d outputs, %d controls, %d screen parameters%s" % (
        COUNTS["output"], COUNTS["control"], COUNTS["screen"], "" if new != text else " (no change)"))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
