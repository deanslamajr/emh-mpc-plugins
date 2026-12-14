#!/usr/bin/env python3
"""check_subpages.py [--selftest] [--keys N] <TUI.json> : check every sub-page key of a built skin. Exit 1 on a fault.

A sub-page key writes MPC's "SubTab/<tab>" handle (kit patch 05, layout attribute subpage=). The rules come from the
device tests of 2026-11-27: MPC scales the key's buttonId by its radio group, and only a group of 5 on a
tab of 5 sub-pages or fewer gave buttonId = sub-page in each test. A group of 2 or 3 showed the wrong sub-page or a
blank page. The key also points at its own tab, and the sub-page it shows exists. Probe PK2 (2026-12-11, device):
on a tab of 2 sub-pages, buttonId 1 in the group of 5 showed sub-page 0, and buttonId 4 showed sub-page 1. So kit
patch 05 gives sub-page 1 of a 2-sub-page tab buttonId 4, and this check reads that id as sub-page 1.

--keys N: the skin must have N sub-page keys. --selftest: fail controls first: a copy of the skin with one key in a
group of 3, one that points at another tab and one that points past the last sub-page must each give a fault.
plugin/modrunner/check_subpages.py imports check() and adds the rules of the Mod Runner pick panel.
"""
import copy
import json
import sys


def tabs_and_defs(t):
    pd = t["pageData"]
    defs = {d["key"]: d for d in pd["componentDefinitions"]["localComponentDefinitions"]}
    subs = {}
    for tb in pd["tabs"]:
        subs[tb["fnKeyIndex"]] = subs.get(tb["fnKeyIndex"], 0) + 1
    return pd["tabs"], defs, subs


def key_buttons(t):
    """Each sub-page key: (tab, its component, its handle value, its Button data or None, how many buttons)."""
    tabs, defs, _ = tabs_and_defs(t)
    out = []
    for tb in tabs:
        for c in defs[tb["componentName"]]["value"]["componentsData"]:
            for m in c["handle remapping"]["map"]:
                if not m["value"].startswith(("SubTab/", "CurrentSubTab")):
                    continue
                btns = [s for s in defs[c["componentData"]["type"]]["value"]["componentsData"]
                        if s["componentData"]["type"] == "Button" and s["componentData"]["data"].get("handleName") == m["key"]]
                out.append((tb, c, m["value"], btns[0]["componentData"]["data"] if len(btns) == 1 else None, len(btns)))
    return out


def check(t):
    """Returns (the number of sub-page keys, the faults)."""
    _, _, subs = tabs_and_defs(t)
    faults, keys = [], 0
    for tb, c, value, d, nb in key_buttons(t):
        keys += 1
        where = "%s, %s" % (tb["tabName"], c["componentData"]["type"])
        if value != "SubTab/%d" % tb["fnKeyIndex"]:
            faults.append("%s: handle %s, but the key is on tab %d" % (where, value, tb["fnKeyIndex"]))
            continue
        if d is None:
            faults.append("%s: %d buttons on the handle" % (where, nb))
            continue
        if d["numButtonsInGroup"] != 5:
            faults.append("%s: a radio group of %d, not 5 (MPC then shows another sub-page)" % (where, d["numButtonsInGroup"]))
        if subs[tb["fnKeyIndex"]] > 5:
            faults.append("%s: the tab has %d sub-pages, tested for 5 at most" % (where, subs[tb["fnKeyIndex"]]))
        n_, bid = subs[tb["fnKeyIndex"]], d["buttonId"]
        sp = (bid // 4 if bid in (0, 4) else -1) if n_ == 2 else bid   # PK2: a 2-sub-page tab uses ids 0 and 4
        if not 0 <= sp < n_:
            faults.append("%s: sub-page %d (buttonId %d), the tab has %d" % (where, sp, bid, n_))
    return keys, faults


def selftest(t):
    """Fail controls: each mutation of one key must give a fault. Returns the controls that did not."""
    bad = []
    for name, mutate in (("a group of 3", lambda d, m: d.__setitem__("numButtonsInGroup", 3)),
                         ("another tab", lambda d, m: m.__setitem__("value", "SubTab/99")),
                         ("past the last sub-page", lambda d, m: d.__setitem__("buttonId", 5))):
        u = copy.deepcopy(t)
        tabs, defs, _ = tabs_and_defs(u)
        done = False
        for tb in tabs:
            for c in defs[tb["componentName"]]["value"]["componentsData"]:
                for m in c["handle remapping"]["map"]:
                    if done or not m["value"].startswith("SubTab/"):
                        continue
                    for s in defs[c["componentData"]["type"]]["value"]["componentsData"]:
                        if s["componentData"]["type"] == "Button" and s["componentData"]["data"].get("handleName") == m["key"]:
                            mutate(s["componentData"]["data"], m)
                            done = True
        if not done or not check(u)[1]:
            bad.append(name)
    return bad


def main(argv):
    want, st = None, False
    while argv and argv[0].startswith("--"):
        if argv[0] == "--keys":
            want, argv = int(argv[1]), argv[2:]
        elif argv[0] == "--selftest":
            st, argv = True, argv[1:]
        else:
            sys.exit(__doc__)
    if len(argv) != 1:
        sys.exit(__doc__)
    t = json.load(open(argv[0]))
    keys, faults = check(t)
    if want is not None and keys != want:
        faults.append("%d sub-page keys, want %d" % (keys, want))
    if st:
        missed = selftest(t)
        print("check_subpages: fail controls: %d of 3 give a fault%s" % (3 - len(missed), (": not " + ", ".join(missed)) if missed else ""))
        faults += ["the fail control %r gives no fault" % m for m in missed]
    for f in faults:
        print("check_subpages: " + f)
    print("check_subpages: %d sub-page keys, %d faults" % (keys, len(faults)))
    return 1 if faults else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
