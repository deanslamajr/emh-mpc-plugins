#!/bin/zsh
# chrun.sh SEQ [EXPECT.json]: one chapter check of the swlt demo ("EMH Demo") on the device, three observers.
#   1. tools/chcheck.py on sequence SEQ (from 0; select it and swlt's track on MPC first): the automation by the
#      commander's polls.
#   2. The skipback addin's last seconds of audio: the level of each 2 s window (a silent window is a fail).
#   3. swlt.log (Log On): the SEND lines that this run wrote, counted by destination, format, channel and lane
#      ("d=1 fmt=7b ch=1 lane=A"). Since swlt 0.4.3 each destination n sends on lane n (channel n in the demo).
#      The tally reads only the bytes that the log grew by during the run: its size is read before the run, and the
#      tally starts at that offset. (Before 2026-12-06 it filtered the whole log by the wall clock, and lines of
#      earlier days got through: the deploy copies the old swlt.log, 525 MB, into the new plugin folder.)
# EXPECT.json: the file of tools/demo_gen.py --expect for the project on the device (default: $CH_EXPECT).
# The device: tools/mpc.sh (MPC_HOST from the environment), and the SSH tunnel to the device for tools/chcheck.py.
# The audio goes to build/chrun/chSEQ.wav.
#   chrun.sh --selftest    the tally on a synthetic log on this computer (no device): only the new lines count
set -eu
LOG='/nvme/Synths/EMH - VST - Super Wavetable LFO Turbo/swlt.log'

# The device commands (busybox ash: wc -c, tr, tail -c +N, awk, sort, uniq). $1 is the log's path. wc pads with spaces
# on some systems (macOS), so tr takes them out.
size_cmd() { print -r -- "(wc -c < '$1' || echo 0) 2>/dev/null | tr -d ' '"; }
# $1 the log, $2 the size before the run. A log that is shorter now (a new file) is read from its start.
tally_cmd() {
  print -r -- "n=\$(wc -c < '$1' | tr -d ' '); o=$2; [ \"\$n\" -lt \"\$o\" ] && o=0; tail -c +\$((o + 1)) '$1' | awk '/^SEND/ {print \$4, \$5, \$6, \$7}' | sort | uniq -c"
}

if [ "${1:-}" = --selftest ]; then
  T=$(mktemp -d); L=$T/swlt.log
  print 'SEND  t=1.000 f=1 d=1 fmt=NRPN ch=1 lane=- cc=1 nrpn=0/0 v=1 out=0 ph=0 lsb=0' > $L   # an old line
  print 'HB    t=2.000 rt=1700000000.000 frames=1' >> $L
  o=$(sh -c "$(size_cmd $L)")
  for i in 1 2 3; do print "SEND  t=3.00$i f=2 d=1 fmt=7b ch=1 lane=A cc=1 nrpn=0/0 v=$i out=0 ph=0 lsb=0" >> $L; done
  print 'SEND  t=3.100 f=3 d=4 fmt=7b ch=4 lane=D cc=103 nrpn=0/0 v=9 out=0 ph=0 lsb=0' >> $L
  got=$(sh -c "$(tally_cmd $L $o)" | tr -s ' ' | sed 's/^ //')
  want=$'3 d=1 fmt=7b ch=1 lane=A\n1 d=4 fmt=7b ch=4 lane=D'
  new=$(sh -c "$(tally_cmd $L 999999)" | tr -s ' ' | sed 's/^ //' | awk '{s += $1} END {print s}')   # a shorter log
  rm -rf $T
  if [ "$got" = "$want" ] && [ "$new" = 5 ]; then print "chrun.sh selftest: PASSED (the old line is not counted)"; exit 0; fi
  print "chrun.sh selftest: FAILED: got [$got], from a shorter log $new lines (want 5)"; exit 1
fi

SEQ=$1
EXPECT=${2:-${CH_EXPECT:?give EXPECT.json or set CH_EXPECT}}
R=${0:A:h:h}
OUT=$R/build/chrun; mkdir -p $OUT
cd $R
off=$(tools/mpc.sh "$(size_cmd $LOG)" 2>/dev/null | tr -d ' \r')
python3 $R/tools/chcheck.py $EXPECT $SEQ 2>&1 | tail -n 9
out=$(tools/mpc.sh "rm -f /tmp/mpc-addin-skipback.done; touch /tmp/mpc-addin-skipback.trigger; for i in 1 2 3 4 5 6 7 8 9 10; do sleep 1; [ -f /tmp/mpc-addin-skipback.done ] && break; done; cat /tmp/mpc-addin-skipback.done" 2>/dev/null)
wav=$(echo "$out" | tail -n 1 | cut -d' ' -f2-); tools/mpc.sh "cat '$wav'" 2>/dev/null > $OUT/ch$SEQ.wav
python3 - $OUT/ch$SEQ.wav <<'PY'
import sys, numpy as np
sys.path.insert(0, 'tools'); import sa_case as s
x, sr = s.load24(sys.argv[1]); x = x.mean(axis=1) if x.ndim > 1 else x; n = int(2 * sr)
L = [20 * np.log10(np.sqrt(np.mean(x[i:i + n] ** 2)) + 1e-12) for i in range(0, len(x) - n + 1, n)]
print('skipback 2 s windows dB:', ' '.join(f'{v:.0f}' for v in L))
PY
print "swlt.log SEND lines of this run (from byte ${off:-0}):"
tools/mpc.sh "$(tally_cmd $LOG ${off:-0})" 2>/dev/null
