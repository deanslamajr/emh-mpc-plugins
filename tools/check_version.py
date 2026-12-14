#!/usr/bin/env python3
"""check_version.py <plugin folder>: the plugin's version agrees in its three places.

  vst.json "version"     the VST2 int, major*1000 + minor*100 + patch*10 + build (the kit's docs/PORTING.md: 400 is 0.4.0)
  engine.c VERSION       the string in the log header, "x.y.z"
  build/skin/*/version.xml  the four-part version that MPC lists (the kit writes it from vst.json; checked after a build)

Exit 1 on a mismatch. build.sh test runs it.
"""
import glob
import json
import os
import re
import sys


def main(argv):
    if len(argv) != 2:
        sys.exit(__doc__)
    d = argv[1]
    v = json.load(open(os.path.join(d, "vst.json")))["version"]
    parts = (v // 1000, (v // 100) % 10, (v // 10) % 10, v % 10)
    want = "%d.%d.%d" % parts[:3]
    bad = []
    m = re.search(r'^#define VERSION "([^"]*)"', open(os.path.join(d, "engine.c")).read(), re.M)
    if not m or m.group(1) != want:
        bad.append("engine.c VERSION is %r, vst.json %d is %s" % (m and m.group(1), v, want))
    xml = glob.glob(os.path.join(d, "build", "skin", "*", "version.xml"))
    four = "%d.%d.%d.%d" % parts
    if len(xml) != 1:
        bad.append("no single build/skin/*/version.xml (run build.sh first)")
    elif "<version>%s</version>" % four not in open(xml[0]).read():
        bad.append("%s does not say %s" % (xml[0], four))
    if bad:
        print("check_version: FAIL: " + "; ".join(bad), file=sys.stderr)
        return 1
    print("check_version: %s %s (vst.json %d, engine.c, version.xml %s)" % (os.path.basename(os.path.abspath(d)), want, v, four))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
