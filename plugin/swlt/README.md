# Super Wavetable LFO Turbo

Super Wavetable LFO Turbo (vendor EMH) is an LFO plugin for the Akai MPC Live III. This manual is for version 0.6.1.

The plugin makes no sound. It plays a wave from one of 26 wavetables and sends it to four destinations. Each
destination goes out in two ways:

- As MIDI: 7-bit CC, 14-bit CC, NRPN or pitch bend. The MIDI leaves through the plugin's own MIDI port, so a MIDI
  track can send it to an internal synth, a USB device or a DIN cable.
- As a number: the outputs "+ D1 Mod" to "+ D4 Mod". Another plugin can read them. The routing plugin Mod Runner 1985
  uses them as sources to move any parameter of a third-party plugin. See the manual of Mod Runner 1985.

In FREE mode, one cycle of the LFO lasts from 0.1 second to about 3 years. In TEMPO mode, the speed goes from 24
cycles a beat (16x triplet) down to one cycle in 98304 beats (1/65536 dotted).

## Contents

- [Requirements](#requirements)
- [Install from the community catalog](#install-from-the-community-catalog)
- [First steps](#first-steps)
- [The pages](#the-pages)
- [LFO tab, sub-page LFO](#lfo-tab-sub-page-lfo)
- [LFO tab, sub-page Shape](#lfo-tab-sub-page-shape)
- [LFO tab, sub-page Steps](#lfo-tab-sub-page-steps)
- [LFO tab, sub-page Scan](#lfo-tab-sub-page-scan)
- [LFO tab, sub-page Random](#lfo-tab-sub-page-random)
- [TRIG tab, sub-page Trigger](#trig-tab-sub-page-trigger)
- [TRIG tab, sub-page Timing](#trig-tab-sub-page-timing)
- [DEST tab, sub-page Route](#dest-tab-sub-page-route)
- [DEST tab, sub-pages Dest 1 to Dest 4](#dest-tab-sub-pages-dest-1-to-dest-4)
- [MASTER tab](#master-tab)
- [SETUP tab](#setup-tab)
- [Controls without a tile](#controls-without-a-tile)
- [The 26 tables](#the-26-tables)
- [Rate, Sync and Rate Range](#rate-sync-and-rate-range)
- [MIDI formats](#midi-formats)
- [What a synth follows](#what-a-synth-follows)
- [Move any parameter with MPC's MIDI Learn](#move-any-parameter-with-mpcs-midi-learn)
- [The Mod outputs](#the-mod-outputs)
- [Q-Links](#q-links)
- [The quiet screen](#the-quiet-screen)
- [What the project saves](#what-the-project-saves)
- [Parameter lists in MPC](#parameter-lists-in-mpc)
- [Known limits](#known-limits)

## Requirements

- An MPC with the Gen2 (aarch64) hardware. The plugin was tested only on the MPC Live III.
- The MPC 3.10.0 software. Other versions are not tested.

## Install from the community catalog

TODO: the release is not in the community catalog yet. Add the install steps here.

## First steps

1. Load Super Wavetable LFO Turbo on a plugin track. It makes no sound.
2. Make a MIDI track.
3. Set the MIDI track's input to "Super Wavetable LFO Turbo Out".
4. Set the MIDI track's output to the synth that you want to move.
5. On the DEST tab, set destination 1 to the CC number that the synth listens to.

A new instance sends 7-bit CC 1 on channel 1 from destination 1, on Route lane A. Destinations 2 to 4 are off. If
you tap their ON, they send on lanes B, C and D: channels 2, 3 and 4. (Version 0.4.2 sent them on channel 1.)

A second instance of the plugin opens a second port, "Super Wavetable LFO Turbo 2 Out". At the next load of the
project, the port names stay the same.

## The pages

The plugin page has five tabs:

| Tab | Sub-pages | What it holds |
| --- | --- | --- |
| LFO | LFO, Shape, Steps, Scan, Random | The wave: table, position, rate, phase, sync, reset. Shape: Reverse, Skew and Smooth. Steps: Steps. Scan moves the position by itself. Random adds a random line to the wave. |
| TRIG | Trigger, Timing | Trigger: what a trigger does, which notes trigger, Reset Quantize, a RESET key. Timing: Delay, Fade and Cycle Reset. |
| DEST | Route, Dest 1, Dest 2, Dest 3, Dest 4 | Route: MIDI OUT, and which MIDI channels each destination sends on. Dest 1 to 4: one destination on each sub-page, with the views LEVEL, WAVE and OUT |
| MASTER | none | Level, Velocity to Level and Spread for all four destinations, a meter of each output, and FREEZE for all four (version 0.5.9). |
| SETUP | none | Log, Max Rate and the readouts |

Each sub-page has its own Q-Link bank. MPC shows the sub-page names of a tab. TODO: check the name and the place of
MPC's control that switches between the sub-pages.

The LFO tab has five page keys at the top of each of its sub-pages: LFO, SHAPE, STEPS, SCAN and RANDOM (version
0.5.0). Tap a key to show its sub-page. The key of the sub-page that shows is blue. The lower half of the five
sub-pages is the same: the wave window, SYNC, PHASE RESET and the TRACE keys.

The TRIG tab (version 0.5.8) has two page keys at the top of both sub-pages: TRIGGER and TIMING. They work as the
page keys of the LFO tab.

## LFO tab, sub-page LFO

| Control | Range | Default | What it does |
| --- | --- | --- | --- |
| TABLE | 26 tables | Basic | The wavetable. See [The 26 tables](#the-26-tables). |
| POSITION | 0 to 100 % | 0 % | The place between the frames of the table. 0 % is the first frame and 100 % is the last frame. The plugin blends two neighbor frames. |
| RATE | one band of speeds | beat (Tempo) | The speed of the LFO. The tile shows the speed in words. See [Rate, Sync and Rate Range](#rate-sync-and-rate-range). |
| Rate Range keys: NORMAL, SUPER SLOW, TURBO SLOW | 3 bands | NORMAL | The band of speeds that the RATE slider covers. The keys are in the title row of the RATE tile. |
| PHASE | 0 to 360 deg | 0 deg | Moves the start of the cycle. |
| SYNC | TEMPO, FREE | TEMPO | TEMPO follows MPC's song position. FREE runs on the plugin's own clock. Tap the tile to switch. |
| PHASE RESET | tap | none | Restarts the cycle. In FREE it sets the phase to 0. In TEMPO the cycle starts again at the song position of the reset. TRIGGER MODE changes what a reset does. The tile lights for about 0.25 seconds at each reset. |

The wave window shows one cycle of the current table at the current position. It has 64 columns:

- Phase moves the drawn wave. The playhead stays at the time in the cycle. So the column under the playhead shows the
  value that goes out now.
- The playhead is a pale bar with a white dash.
- A meter at the right edge of the window shows the value of the wave now.
- The window draws a new shape at most 7.5 times a second.
- At a speed above 15 cycles a second, the playhead and the meter stop, because the screen is too slow for them.

A reset also makes each destination send its next value at once.

The TRACE keys LIVE, PAUSE and OFF are under SYNC and PHASE RESET (version 0.5.0). They are the TRACE of the Dest
pages: LIVE draws the windows, PAUSE keeps the last picture, OFF draws nothing.

Since version 0.5.0 the wave window and its meter show the wave after Steps, Reverse, Skew and Random. Depth, Curve,
Min, Max, Smooth and Quantize act on each destination, so the Dest pages show them.

## LFO tab, sub-page Shape

Version 0.5.0. These controls act on the wave of all four destinations. At their defaults the wave does not change.

| Control | Range | Default | What it does |
| --- | --- | --- | --- |
| REVERSE | Off, On | Off | Plays the cycle backward. Tap the tile to switch. |
| SKEW | 0 to 100 % | 50 % | Moves the middle of the cycle. At 50 % the wave does not change. Below 50 % the first half of the wave plays faster and the second half slower. Above 50 % it is the other way. The three small pictures show a sine at 0 %, 50 % and 100 %. |
| SMOOTH | 0 to 100 % | 0 % | Rounds the corners of the value that each destination sends. The value glides toward the wave. At 100 % the glide takes about 1/8 of the destination's cycle, and 2 seconds at most. 0 % is off. |

## LFO tab, sub-page Steps

Version 0.5.0. The STEPS row has keys for common values and a stepper (the "-" and "+" keys) for any value.

| Control | Range | Default | What it does |
| --- | --- | --- | --- |
| STEPS | Off, 2 to 32 | Off | Cuts the cycle into that many steps. In each step the wave holds the value of the step's start. Keys: OFF, 2, 3, 4, 6, 8, 12, 16, 24, 32. |

The last key of the row has no label. It lights when the value is not on a key of the row, for example Steps 5, and
then it shows the value. A tap on it does nothing. Use the stepper for such a value.

Until version 0.5.6 this sub-page also had QUANTIZE and its span, for all four destinations. Since version 0.5.7 each
destination has its own Quantize, on the QUANT view of its Dest sub-page.

## LFO tab, sub-page Scan

Scan moves POSITION by itself. The scan uses the same clock as the phase. So the same song position, or the same
FREE time, gives the same position every time.

| Control | Range | Default | What it does |
| --- | --- | --- | --- |
| SCAN | Off, On | Off | Starts and stops the scan. Tap the tile to switch. |
| MODE | SMOOTH, STEP, RANDOM | SMOOTH | SMOOTH: the position glides all the time. STEP: the position jumps once at the start of each cycle, so each cycle plays one frame. RANDOM (version 0.5.0): the position jumps to a random place in the range at the start of each cycle. SEED sets the order of the places. CYCLES does not change RANDOM. |
| CYCLES | 2, 4, 8, 16, 32, 64 | 8 | The number of LFO cycles for one scan. In MODE RANDOM, SEED is in its place. |
| SEED | 0 to 99 | 0 | Scan Seed (version 0.5.2). Only in MODE RANDOM, in the place of CYCLES: tap - or +. It sets the order of the random places. The same seed gives the same order. The SEED of the Random sub-page does not change it. Until version 0.5.1, Scan RANDOM used the Random SEED. SEED has no Q-Link. |
| RANGE | 0 to 100 % | 100 % | How far the scan moves the position up from the POSITION slider. |
| SHAPE | BOUNCE, WRAP | BOUNCE | What happens at the end of the range. BOUNCE goes back down. WRAP jumps back to the start. |
| ON TRIGGER | RESTART, RUN ON | RESTART | This is Scan On Trigger (version 0.4.4), on the page since version 0.5.0. RESTART: after a trigger, the scan starts again at its first cycle. RUN ON: the scan goes on as if no trigger came. |

While SCAN is off, MODE, CYCLES (or SEED), RANGE, SHAPE and ON TRIGGER are grey, and they are off in fact (version 0.4.7,
SEED since 0.5.2): a tap, a Q-Link turn or automation does not change them, and MPC shows the old value again. Turn SCAN on to change them. A saved
project still loads them.

## LFO tab, sub-page Random

Version 0.5.0. Random makes a random line of steps and adds it to the wave, or plays it instead of the wave. The line
is the same each time you play from the same place, because it comes from the SEED and the number of the cycle, not
from a clock. Each destination reads the line at its own cycle, so a destination at x2 plays the line twice as fast.

| Control | Range | Default | What it does |
| --- | --- | --- | --- |
| MODE | OFF, ADD, REPLACE | OFF | OFF: no random line. ADD: the line is added to the wave. REPLACE: the line is the wave. |
| KIND | STEPPED, SMOOTH | STEPPED | STEPPED: the line jumps at each step. SMOOTH: the line glides from one step to the next. |
| AMOUNT | 0 to 100 % | 50 % | How much of the line ADD adds. REPLACE does not use it, so it is grey in REPLACE. |
| VARIANCE | 0 to 100 % | 100 % | How far the line strays from the middle. At 0 % the line is flat. |
| STEPS | 1 to 16 | 4 | The steps of the line in one cycle. |
| SEED | 0 to 99 | 0 | Picks another line. The same seed gives the same line. |

While MODE is OFF, KIND, AMOUNT, VARIANCE, STEPS and SEED are grey. Since version 0.5.1 they are also locked, as
SCAN's controls are. A tap, the - and + keys, a Q-Link, automation and the parameter list do not change them. MPC then
shows the old value again. In REPLACE, AMOUNT is grey and locked in the same way, and the others work. To change them,
set MODE to ADD or REPLACE. MODE itself is never locked. A saved project still loads them. This SEED is for the random line
only. Scan RANDOM has its own SEED on the Scan sub-page (version 0.5.2).

## TRIG tab, sub-page Trigger

Version 0.5.8. A trigger is a tap on RESET (on this page or PHASE RESET on the LFO tab), the Reset Q-Link, or a note-on
that TRIGGER MODE and NOTES let in. The plugin hears the notes of its own track. This sub-page has no Q-Link.

| Control | Range | Default | What it does |
| --- | --- | --- | --- |
| TRIGGER MODE | FREE, RETRIG, HOLD, ONE-SHOT, HALF | FREE | What a trigger does. Each row tells it in a short hint. See the list below. |
| REPEATS | 1 to 16 | 1 | Shows only in ONE-SHOT. A trigger plays this many cycles of each destination, then the destination rests. |
| NOTES | EACH NOTE, FIRST NOTE, ONE NOTE | EACH NOTE | Which note-ons trigger. In FREE the keys are grey, because FREE ignores notes. |
| TRIGGER NOTE | 0 to 127 | 60 | Shows only for ONE NOTE. The keys -10, -1, +1 and +10 change it. |
| RESET QUANTIZE | OFF, 1/16, BEAT, BAR | OFF | While MPC plays, a trigger waits for the next 1/16, beat or bar of the song. OFF: the trigger acts at once. |
| RESET (TRY IT) | tap | none | One trigger now. It works in each mode, also in FREE. |

The five Trigger Modes:

- FREE: the plugin ignores notes. A RESET restarts the cycle.
- RETRIG: a trigger restarts the cycle.
- HOLD: a trigger holds the value of each destination. The cycle runs on unseen. The next trigger holds the value of
  that moment. Before the first trigger, the value moves as in FREE.
- ONE-SHOT: each destination rests at the end of its cycle. A trigger plays REPEATS cycles of each destination, then
  the destination rests again. A destination at x2 ends first, and one at x1/2 ends last.
- HALF: as ONE-SHOT, but each destination plays half of its cycle. HALF ignores REPEATS.

NOTES:

- EACH NOTE: each note-on triggers.
- FIRST NOTE: a note-on triggers only when no other note is held. A chord triggers once. The next trigger comes after
  you release all notes. The plugin knows a note by its number only. A note-off clears its note on any channel, because
  MPC can send the note-on and the note-off on different channels.
- ONE NOTE: only the note TRIGGER NOTE triggers, on any channel. The other notes do nothing.

RESET QUANTIZE counts a bar as 4 beats, also in other time signatures. While MPC plays, the old cycle runs on until the
line comes. Then the cycle starts at that line. In FREE the phase starts at the line too. While MPC is stopped, a
trigger acts at once. A play start, a loop jump or a move of the song position drops a trigger that waits.

## TRIG tab, sub-page Timing

Version 0.5.8. The Q-Links of this sub-page are DELAY and FADE.

| Control | Range | Default | What it does |
| --- | --- | --- | --- |
| DELAY | Off to 16 beats (TEMPO), Off, then up to 10 s (FREE) | Off | After each cycle start, each destination sends its Center for this time. Then the wave comes. |
| WAIT, RUN | WAIT, RUN | WAIT | Delay Mode. WAIT: the wave starts after the delay, at the start of its cycle. RUN: the wave runs silent during the delay, and it comes in at the place where it is. |
| FADE | IN 16 beats to OFF to OUT 16 beats (TEMPO), IN 10 s to OFF to OUT 10 s (FREE) | OFF | Left of the middle: after the delay the wave grows from Center to its full size in this time. Right of the middle: it shrinks from full size to Center in this time, and then stays at Center until the next cycle start. |
| CYCLE RESET | OFF, PLAY START, EVERY N BARS | OFF | How the song restarts the cycle. See below. |
| BARS | 1, 2, 4, 8, 16, 32, 64 | 4 | Shows only for EVERY N BARS. N, the length of the restart in bars of 4 beats. |

In TEMPO, DELAY and FADE count in beats: Off, 1/4, 1/2, 1, 2, 3, 4, 6, 8, 12 and 16 beats. In FREE they count in
seconds. The first eleventh of each slider (each side of FADE) is Off in both, so a value that reads Off in TEMPO is
also off in FREE. Past it, FREE goes from near 0 s up to 10 s at the end of the slider. The text under each slider
shows the value in the unit of the current SYNC, for example "2 beats", "0.65 s" or "IN 4 beats". The picture between the sliders shows a trigger, the delay and a fade-in.

A cycle start is each of these events: a trigger that restarts the cycle (all modes but HOLD), a play start, a loop
jump, a move of the song position, and a line of EVERY N BARS. DELAY and FADE count from the last cycle start. In
TEMPO with CYCLE RESET OFF, a play start puts the cycle start at the start of the song, as in earlier versions. So the
delay then counts from the start of the song.

DELAY and FADE act as Depth does: they move the value toward Center. They act after Curve, and before Min, Max and
Quantize. The Mod outputs "+ D1 Mod" to "+ D4 Mod" carry the same value as the MIDI output.

CYCLE RESET:

- OFF: as before version 0.5.8. In TEMPO the wave follows the song position. In FREE the song does not move the cycle.
- PLAY START: each play start, and each loop jump, starts the wave at its beginning, at that place in the song. This
  works in TEMPO and in FREE.
- EVERY N BARS: while MPC plays, the cycle starts again at each line of N bars (N x 4 beats, counted from the start
  of the song). This works in TEMPO and in FREE. While MPC is stopped, nothing happens. A ONE-SHOT that a trigger
  started plays again from each line.

## DEST tab, sub-page Route

Route sends one destination on several MIDI channels at once. For example, one vibrato goes to two synth tracks, or
one filter sweep goes to a pad track and a bass track. Each track then listens to its own channel (MPC's Track
settings, INPUT CHANNEL).

A lane is one MIDI channel. Route has four lanes, A to D, in four columns. The rows are the destinations D1 to D4. A
pad in the grid connects a destination to a lane. The lanes are the only way to set the channel of a destination: a
destination sends on the channels of its lit pads, and on no other channel.

| Control | Range | Default | What it does |
| --- | --- | --- | --- |
| LANE A to LANE D, with - and + | 1 to 16 | 1, 2, 3 and 4 | The MIDI channel of the lane ("CH 1" between the keys). |
| Grid pads (D1 to D4 by A to D) | Off, On | D1-A, D2-B, D3-C and D4-D On, the other 12 Off | On: the destination sends on the channel of this lane. |
| D1 to D4 keys | | | Show the Dest page of the destination. |
| ON | Off, On | as on the Dest page | The ON key of the destination, the same as the ON pad on its Dest page. |
| MIDI OUT | Off, On | On | Switches the MIDI output of the plugin. Off: no MIDI leaves the plugin. The outputs "+ D1 Mod" to "+ D4 Mod" keep running. MIDI OUT has no Q-Link, and it is not automatable. |

Each destination has its own colour: D1 peach, D2 surf blue, D3 wine, D4 lime. The colour shows on its row and key
on Route (each row in a light tint of it, all four alike), in the header of its Dest page, and on its VALUE row on
SETUP. A lit pad takes the colour of its row. On
Route, red stays the colour of ON. On the Dest pages, the ON pad and the wave bars of the window take the colour of
the destination (D3's bars are a lighter wine, because wine is dark on the window).

The rules:

- A destination sends only if three things are true: its ON is on, MIDI OUT is on, and at least one of its pads is
  lit.
- A destination sends on the channels of its lit pads, in the order A to D.
- A destination with no lit pad sends nothing. Its row shows four OFF pads, and its VALUE readout shows "no lane". Its
  Mod output keeps running.
- When the first pad of a destination lights, its current value leaves at once.
- If two lanes of a destination have the same channel, the destination sends on that channel once.
- Each channel gets the full message of a value: for example the four messages of NRPN on lane A, then the four on
  lane B. All copies of one value leave at the same time with the same value.
- MAX RATE counts values, not copies. A destination on four lanes sends four times the messages. See
  [Known limits](#known-limits).
- A destination that is off, or MIDI OUT off, sends on no lane. The pads keep their state.
- A change of a pad or of a lane channel sends the current value at once on all channels of the destination. A channel
  that leaves a destination gets no last message. Its synth holds the last value.
- Two destinations with the same message on the same channel fight. Give them different numbers.

Example: D1, D2 and D4 go to track X, and D3 and D4 go to track Y. Set track X's INPUT CHANNEL to 1 and track Y's to
2. Set LANE A to 1 and LANE B to 2. Light the pads D1-A, D2-A, D4-A, D3-B and D4-B. Give D1, D2 and D4 different
messages (for example CC 1, CC 74 and BEND), because they all go to the synth of track X.

A new instance has D1 on lane A, D2 on lane B, D3 on lane C and D4 on lane D, with the lanes on channels 1 to 4. So
each destination has its own channel.

## DEST tab, sub-pages Dest 1 to Dest 4

Each sub-page is one destination, with the title "DESTINATION 1" to "DESTINATION 4". All four destinations use the
same wave. Each destination has its own settings.

Each Dest sub-page has four views. The header keys LEVEL, WAVE, OUT and QUANT switch the view. Version 0.4.6 added
the first three, and version 0.5.7 added QUANT. ROUTE shows the Route sub-page. Each destination keeps its last view,
and the project saves it. The window, VALUE, TRACE, the ON pad and the FREEZE pad show in all four views.

| Control | View | Range | Default | What it does |
| --- | --- | --- | --- | --- |
| CENTER | LEVEL | 0 to 100 % | 50 % | The middle of the output. |
| DEPTH | LEVEL | -100 to 100 % | 100 % | How far the output moves around CENTER. A negative DEPTH turns the wave upside down. |
| CURVE keys | LEVEL | -100, -50, -25, 0, +25, +50, +100 | 0 | Bends the value (see Curve below). The picture at the right shows the curve. |
| PHASE | WAVE | 0 to 360 deg | 0 deg | See Phase below. |
| POSITION | WAVE | -100 to 100 % | 0 % | See Position below. |
| RATE keys | WAVE | x1/4 to x4 | x1 | See Rate below. |
| CLIP, SCALE | OUT | 2 keys | CLIP | The Min/Max Mode. See below. |
| MIN, MAX | OUT | 0 to 100 % | 0 %, 100 % | See Min and Max below. |
| FORMAT keys: 7-BIT, 14-BIT, NRPN, BEND | OUT | 4 formats | 7-BIT | The MIDI message type. See [MIDI formats](#midi-formats). The fields to the right change with the format. |
| CC NUMBER, with -10, -1, +1, +10 | OUT | 0 to 119 | 1, 2, 3 and 4 for destinations 1 to 4 | The controller number (7-BIT), or the MSB controller (14-BIT). |
| CC LSB, with -10, -1, +1, +10 (14-BIT only) | OUT | AUTO, or a controller 0 to 127 | AUTO | The LSB controller. AUTO is the MSB number + 32. The readout shows "Auto 33". If AUTO has no pair, it shows "none". |
| NRPN MSB and NRPN LSB, with -10, -1, +1, +10 (NRPN only) | OUT | 0 to 127 each | 0 | The NRPN parameter number. |
| BEND RANGE, with - and + (BEND only) | OUT | 1 to 24 semitones | 2 | See Bend Range below. Set the same range on the synth. |
| QUANTIZE keys | QUANT | Off, 2 to 16, SEMI | Off | See Quantize below. Keys: OFF, 2, 3, 4, 8, 12, 16, and SEMI for BEND only. |
| LEVELS, with + and - | QUANT | Off, 2 to 16, SEMI | Off | The same Quantize as the keys, one step for each tap. |
| SPAN: MIN-MAX, FULL | QUANT | 2 keys | MIN-MAX | Where the Quantize levels are. See Quantize below. |
| ON | all | Off, On | On for destination 1, Off for 2 to 4 | The destination sends MIDI, on the channels of its lanes on Route. Off also holds its Mod output at the last value. The pad has the colour of the destination while it is on. |
| FREEZE | all | Off, On | Off | Holds this destination: the pad shows FROZEN, and the window shows HELD. See Freeze below. |
| TRACE: LIVE, PAUSE, OFF | all | 3 modes | LIVE | The animation of the windows. See below. |
| ROUTE | all | | | Shows the Route sub-page. |

The faders DEPTH and POSITION go from -100 to 100 %, so their 0 is at the middle. A mark across the fader shows the 0,
and the red fill runs from the mark to the knob (version 0.4.7).

The output is CENTER + DEPTH x wave / 2, held between 0 and 100 %. The wave goes from -1 to 1. So DEPTH 100 % and
CENTER 50 % use the full range from 0 to 100 %.

The window "OUTPUT n · ONE PERIOD" shows one period of this destination's output, after DEPTH and CENTER. It has 64
columns and a moving playhead. A short white mark at the left edge of the window shows MIN, and a short white mark at
the right edge shows MAX (version 0.5.4). Version 0.4.7 and 0.4.8 had lines across the window, and version 0.4.9 to
0.5.3 had a mark for MIN and for MAX at each edge. Both forms cost more processor time on the MPC. The marks move with
the MIN and MAX faders, in all three views, and sit where the bars flatten in CLIP or end in SCALE. The fine grey
dashed line is 50 %.

The VALUE readout shows the format and the last value, for example "7b 12", "14b 9000", "NRPN 1495" or "PB 8192". If the
destination is off or MIDI OUT is off, it shows "off". If the destination has no lit pad on Route, it shows "no
lane": the destination sends nothing. A "!" after the format means that 14-BIT fell back to 7-bit, for example
"7b! 64".

TRACE sets the animation of all the windows of the plugin, on the DEST tab and on the LFO tab:

- LIVE: the windows move.
- PAUSE: the pictures stand still.
- OFF: the windows are empty. This uses the least processor time.

TRACE does not change the MIDI or the Mod outputs. The project saves TRACE. The plugin also keeps your last TRACE
choice in the file `prefs/swlt.prefs` in the plugin folder, and a new instance starts with it. The installer keeps the
`prefs` folder when you upgrade or uninstall the plugin. If `prefs/swlt.prefs` is not there, the plugin reads
`swlt.prefs` at the top of the plugin folder, where version 0.6.0 and older kept it.

The FORMAT keys on a Q-Link or the data wheel follow MPC's own count. So a turn moves through the formats slowly. A tap
on a FORMAT key is the fast way.

### Quantize, the QUANT view

Version 0.5.7. Each destination has its own Quantize and Quantize Span. The value moves in equal levels.

- QUANTIZE 2 to 16: the value snaps to that many levels. OFF: no levels.
- SEMI: a pitch bend destination snaps to whole semitones of its Bend Range. The SEMI key shows only when FORMAT is
  BEND. The text "SEMI: semitones" is under it.
- SPAN MIN-MAX puts the levels between the destination's Min and Max. SPAN FULL puts them over the full range, 0 to
  100 %, and the destination uses the levels between its Min and Max. SEMI is the same with both. The text under the
  SPAN keys says which one is on.
- With FULL, if no level lies between Min and Max, the destination sends the level nearest to its range, held inside
  Min and Max.

The last key of the QUANTIZE row has no label. It lights when the value is not on a key of the row, for example 5, and
then it shows the value. A tap on it does nothing. Use the LEVELS stepper for such a value. The stepper goes from OFF
to 2 with "+", and stops at 16. On a BEND destination, "+" goes on from 16 to SEMI. The text under the stepper says "2
to 16", or "2 to 16, then SEMI" for BEND.

If you set SEMI and then change FORMAT from BEND to another format, the destination keeps SEMI but acts as OFF. The
last key of the row and the LEVELS readout show "SEMI", and the text "SEMI acts on BEND only" is under the row. Set
FORMAT to BEND again, and SEMI acts again. A Q-Link, automation or MIDI Learn cannot set SEMI on a destination that is
not BEND: the value stops at 16.

The wave window of the LFO tab shows the wave before Quantize, because each destination has its own.

## MASTER tab

Version 0.5.9. The MASTER tab has one page. Its controls act on all four destinations at once. Its Q-Links are LEVEL,
VELOCITY, SPREAD and FREEZE, in that order.

| Control | Range | Default | What it does |
| --- | --- | --- | --- |
| LEVEL | 0 to 100 % | 100 % | The swing of every destination around its CENTER. At 100 % each destination swings as its own DEPTH sets. At 50 % it swings half as far. At 0 % each destination sends its CENTER only. |
| VELOCITY | 0 to 100 % | 0 % | "Velocity to Level": how much the velocity of the last trigger note sets the swing. See below. |
| SPREAD | 0 to 90 deg | 0 deg | Moves the cycles of the destinations apart. D1 does not move, D2 moves by SPREAD, D3 by 2 x SPREAD and D4 by 3 x SPREAD. |
| FREEZE | Off, On | Off | Holds all four destinations. See below. |

LEVEL acts after CENTER, DEPTH, Curve and the Delay and Fade of the TRIG tab, and before Min, Max, Smooth and
Quantize. So Min and Max still limit the value, and Quantize still gives its steps.

VELOCITY uses the velocity of the last note that acted as a trigger (see [TRIG tab, sub-page
Trigger](#trig-tab-sub-page-trigger)). A note that TRIGGER MODE or NOTES ignores does not count. The swing is LEVEL x (1
- VELOCITY x (1 - velocity / 127)). For example, with VELOCITY at 100 %, a note of velocity 127 gives the full swing
and a note of velocity 64 gives about half of it (64/127). Before the first trigger note, and after a project loads, the swing is
LEVEL alone. With Reset Quantize, the velocity acts when the trigger acts, on the grid line.

SPREAD adds to the PHASE of the LFO and to the Phase of each destination, in TEMPO and in FREE. At SPREAD 45, D2 is 45
degrees later than D1, D3 90 degrees and D4 135 degrees. Next to the fader, four dials show the phase of each
destination, and a line of text gives the numbers.

OUTPUTS NOW has a meter for each destination, in the colour of the destination. A meter shows the value of the
destination's Mod output (see [The Mod outputs](#the-mod-outputs)), from empty at 0 to full at 1, in 29 steps. "off"
under a meter means that the destination's ON pad is off. Then the meter is empty, but the Mod output keeps its last
value. The meters move only
while the plugin page is on MPC's screen, on any tab. See [The quiet screen](#the-quiet-screen).

FREEZE holds all four destinations. Each destination keeps its value and sends nothing new. When you tap FREEZE again,
each destination sends the value of the running cycle at once. A destination whose own FREEZE pad (on its Dest
sub-page) is on stays held. The FREEZE pad of a Dest sub-page shows only its own state. A yellow HELD mark over a
meter shows a destination that a FREEZE pad holds: this pad, its own pad, or both.

With LEVEL at 100 %, VELOCITY at 0 % and SPREAD at 0, the plugin sends the same values as version 0.5.8.

## SETUP tab

| Control | Range | Default | What it does |
| --- | --- | --- | --- |
| LOG | Off, On | Off | Writes each MIDI send to the file `swlt.log` in the plugin folder. |
| MAX RATE | 10, 25, 50, 100 | 50 | The most values a second for each destination, as a hard limit. Route lanes send each value on each lane. |

A destination sends a value only after a change. MAX RATE is a hard limit: in any 1 second, from any start, a
destination sends at most MAX RATE values. This also applies to a value that a reset or a change of a setting sends at
once: if the destination already sent MAX RATE values in the last second, that value waits until the limit lets it go.
With a moving LFO the destination sends close to MAX RATE values a second, evenly spaced. The most MIDI messages in one
second are 4 destinations x 4 lanes x MAX RATE x 4, because a destination sends each value on each of its Route lanes,
and NRPN sends four messages for each value. That is 6400 at MAX RATE 100. A DIN MIDI cable carries about 1000
messages a second. Use a lower MAX RATE, or fewer lanes, for several NRPN destinations on one cable.

Version 0.4.4 removed the RETRIGGER switch from this page. TRIGGER MODE replaces it. Since version 0.5.8 it is on
the TRIG tab. See [TRIG tab, sub-page Trigger](#trig-tab-sub-page-trigger).

The readouts:

| Readout | What it shows |
| --- | --- |
| VALUE 1 to VALUE 4 | The VALUE readout of each destination. See the DEST tab. |
| CYCLE | The time into the cycle and the length of the cycle, for example "4.0s / 5.0s" or "1h05m / 27h46m". "no song pos" or "needs tempo" means that TEMPO has no song position or no tempo from MPC. |
| PORT | The ALSA client and port of the plugin's MIDI port, and the instance number, for example "out 130:0 #1". |

## Controls without a tile

Version 0.4.4 adds the controls below. Version 0.4.6 puts the controls of each destination on its Dest sub-page (see
the DEST tab). The controls for all four destinations have no tile on the plugin page yet. Reach them in MPC's
parameter list, with automation, with MIDI Learn or with Mod Runner 1985. With every new control at its default, each destination
sends the same values as in version 0.4.3. The one change is PHASE RESET in TEMPO: it now restarts the cycle.

Each destination has these controls. Their names start with the destination, for example "D1 Min".

| Control | Range | Default | What it does |
| --- | --- | --- | --- |
| Min | 0 to 100 % | 0 % | The lowest value that the destination sends. Min is always below Max. See below. |
| Max | 0 to 100 % | 100 % | The highest value that the destination sends. Max is always above Min. See below. |
| Min/Max Mode | Clip, Scale | Clip | Clip cuts the wave at Min and Max. Scale fits the whole wave between Min and Max, so no part of it is flat. |
| Curve | -100, -50, -25, 0, +25, +50, +100 | 0 | Bends the value. A plus value keeps the value low for longer and rises late. A minus value rises early. 0 is a straight line. |
| Phase | 0 to 360 deg | 0 deg | Moves this destination's cycle against the LFO. It adds to the PHASE of the LFO. |
| Position | -100 to 100 % | 0 % | Moves this destination's place in the table. It adds to POSITION and to the scan. The sum stays between 0 and 100 %. |
| Rate | x1/4, x1/3, x1/2, x2/3, x1, x3/2, x2, x3, x4 | x1 | The cycles of this destination for each cycle of the LFO. At x2 the destination plays two cycles in one LFO cycle. At x1/2 it plays one cycle in two LFO cycles. It stays locked to the LFO. |
| Freeze | Off, On | Off | On: the destination holds its value and sends nothing. Off: it sends the value of the running cycle at once. |
| Bend Range | 1 to 24 semitones | 2 | The pitch bend range of the synth. Only Quantize SEMI uses it. |

Min is always below Max (version 0.4.9). If you set Min to the value of Max or higher, Min stops 1 % below Max. If you
set Max to the value of Min or lower, Max stops 1 % above Min. The other control does not move. This is the same for
the faders, the Q-Links, automation and the parameter list: the fader goes back to the value that the plugin keeps.

These controls are for all four destinations:

| Control | Range | Default | What it does |
| --- | --- | --- | --- |
| Trigger Mode | Free, Retrig, Hold, One-shot, Half | Free | What a trigger does. Since version 0.5.8 it is TRIGGER MODE on the TRIG tab. See [TRIG tab, sub-page Trigger](#trig-tab-sub-page-trigger). |
| Freeze | Off, On | Off | Holds all four destinations. When you set it to Off, a destination whose own Freeze is On stays held. Since version 0.5.9 it is FREEZE on the MASTER tab. See [MASTER tab](#master-tab). |
| Scan On Trigger | Restart, Run On | Restart | Restart: after a trigger, the scan starts again at its first cycle. Run On: the scan goes on as if no trigger came. Since version 0.5.0 it is ON TRIGGER on the Scan sub-page. |
| Quantize (0.5.6) | Off, 2 to 16, SEMI | Off | Retired in version 0.5.7. Each destination has its own Quantize now. If MPC plays old automation of this parameter, the new value goes to all four destinations. It is not automatable now, so MIDI Learn does not offer it. |
| Quantize Span (0.5.6) | Min-Max, Full | Min-Max | Retired in version 0.5.7, as Quantize. A new value goes to all four destinations. |

The TRIG tab explains the five Trigger Modes. See [TRIG tab, sub-page Trigger](#trig-tab-sub-page-trigger).

Three song events act on the cycle: a play start, a jump of more than one beat while MPC plays (a loop, for example),
and a move of the song position while MPC is stopped. In TEMPO, they put the cycle back on the song, so the value at
a place in the song is the same each time. CYCLE RESET on the TRIG tab changes where they put it. In both TEMPO and FREE, One-shot and Half rest again at these events, and
Hold holds the value of that moment.

At a stop (version 0.4.5), the LFO stands still in TEMPO. Each destination keeps the value it had where play stopped
and sends nothing new. A One-shot or Half that is playing waits. A trigger at a stop restarts the cycle at the place
where play stopped. When play starts again, the rules above apply. Before version 0.4.5 each destination jumped to
another value at a stop, because MPC reports the song position as 0 while it is stopped. FREE does not change at a
stop.

A trigger acts at the start of the next audio block of MPC. Each destination then sends its next value at once.

With LOG on, the log file also has a TRIG line for each trigger and a JUMP line for each jump. Each SEND line also
has the phase (dph=) and the table position (pos=) of the destination. Since version 0.5.8 the TRIG line of a note
has its status byte and note number (st= and n=), a line of EVERY N BARS has src=bars, and a NOTE line shows each
note-on and note-off that reaches the plugin.

## The 26 tables

Each table has 4 to 9 frames. A frame is one cycle of 2048 samples. POSITION moves between the frames. The tables are
the same on every MPC: the random tables use fixed seeds.

| Table | Frames | The frames, from first to last |
| --- | --- | --- |
| Basic | 4 | Sine, triangle, saw, square |
| Pulse | 6 | Pulse width 50 %, 40 %, 30 %, 20 %, 10 %, 5 % |
| Steps | 7 | A rising staircase of 2, 3, 4, 6, 8, 12 and 16 steps |
| Random | 8 | Smooth random curves |
| Envelope | 7 | A rise and a fall, with the peak from 2 % to 98 % of the cycle |
| Curves | 9 | A rise over the cycle, from a log curve through a straight line to an exponential curve |
| Rhythm | 6 | Gate patterns of 2 to 7 hits spread over 16 steps |
| Harmonics | 8 | Frame n adds harmonics 1 to n |
| Fold | 8 | A sine through a wave folder, with more folding in each frame |
| Bounce | 8 | The hops of a bouncing ball |
| Noise | 6 | Noise loops in six colors: violet, blue, white, pink, brown and a darker brown |
| S&H | 8 | Sample and hold: 4, 8, 16 and 32 held random steps, two patterns each |
| Drift | 8 | A slow random walk, with more detail in each frame |
| Chaos | 8 | 16 held steps from the logistic map, from a regular pattern to chaos |
| Lorenz | 8 | Slices of the Lorenz attractor |
| Glitch | 8 | Flat holds with a slow sway, broken by short bursts of steps or jumps |
| 8-Bit | 6 | Sine, triangle and saw at 16 levels, then at 8 levels |
| Arp | 6 | Patterns of 16 semitone steps from -12 to +12, with the root in the middle |
| Tape | 6 | Wow and flutter. A higher POSITION gives more. |
| Wobble | 6 | Wobbles that open fast and close slower, with accents |
| Swing | 6 | 8 gates in each cycle, with the off-beat moved from 50 % to 75 % |
| Funk | 8 | 16-step patterns with accents and ghost notes, from sparse to busy |
| Ratchet | 6 | Repeated falls from a peak in each cycle |
| FM | 8 | A sine with frequency modulation, from none to strong |
| Sync | 8 | A saw that restarts each cycle and runs at 1 to 4 times the rate |
| Heartbeat | 5 | The trace of a heartbeat |

## Rate, Sync and Rate Range

SYNC sets the clock of the LFO:

- TEMPO: the phase comes from MPC's song position. A seek, a loop or a restart gives the same value at the same place
  in the song. TEMPO uses the tempo of MPC.
- FREE: the plugin runs on its own clock and ignores the tempo. The clock is a 64-bit sample counter, so even a very
  long cycle does not drift. The project saves the FREE phase, and the LFO goes on from there at the next load.
  PHASE RESET sets the FREE phase to 0. In TEMPO, PHASE RESET starts the cycle again at the song position of the reset.

The Rate Range keys pick one of three bands. The RATE slider covers the band that you pick. When you change the band,
the slider stays in its place, so the speed jumps to the same place in the new band.

| Band | TEMPO speeds | FREE speeds (cycle length) |
| --- | --- | --- |
| NORMAL | 1/64 dotted to 16x triplet | 0.01 to 10 Hz (100 seconds to 0.1 second) |
| SUPER SLOW | 1/1024 dotted to 1/128 triplet | 0.00001 to 0.01 Hz (about 28 hours to 100 seconds) |
| TURBO SLOW | 1/65536 dotted to 1/2048 triplet | 0.00000001 to 0.00001 Hz (about 3.2 years to 28 hours) |

TEMPO speeds:

- "beat" is one cycle each beat. This is the default.
- "4x" is four cycles each beat. The fastest is "16x triplet".
- "1/4" is one cycle every 4 beats. The slowest is "1/65536 dotted".
- Each speed is also "dotted" (two cycles in the time of three, so slower) and "triplet" (three cycles in the time of
  two, so faster). The RATE tile shows the speed in words, for example "1/4 dotted" or "8x triplet".

FREE speeds are on a log scale. The RATE tile shows the rate in hertz. Below 1 Hz, it also shows the length of one
cycle. Two examples are "0.199 hertz = 5.0 seconds" and "10.0 nanohertz = 3 years 62 days 9 hours".

The CYCLE readout on the SETUP tab shows the time into the cycle and the length of the cycle in both modes.

## MIDI formats

Each destination sends one of four formats:

| Format | What the plugin sends | Resolution |
| --- | --- | --- |
| 7-BIT | One CC message on the CC number | 0 to 127 |
| 14-BIT | The MSB on the CC number, then the LSB on the LSB controller. The MSB goes with every LSB. | 0 to 16383 |
| NRPN | CC 99 (parameter MSB), CC 98 (parameter LSB), CC 6 (value MSB), CC 38 (value LSB), all four every time | 0 to 16383 |
| BEND | Pitch bend. It has no number. | 0 to 16383, center 8192 |

14-BIT with the LSB on AUTO uses the standard pair: the LSB controller is the MSB number + 32. This works only for CC 0
to 31. With AUTO and a CC above 31, the destination sends 7-bit CC, and VALUE shows a "!". Pick an LSB controller to
use 14-BIT on any CC.

The plugin sends the full message each time, so a recording that starts in the middle of a sweep still has every
part.

The plugin sends no notes. It ignores all MIDI input, except a note-on when TRIGGER MODE is not Free. So a track that hears the
plugin's own port does not change the plugin.

## What a synth follows

A synth reacts only to the MIDI messages that it listens to. Most synths listen to pitch bend. Many listen to the mod
wheel (CC 1), but what the wheel does depends on the patch. Few listen to other CC numbers without a setup in the
synth. For any other parameter, use MPC's MIDI Learn (next section).

Device tests on 2026-11-22 (Fabric) and 2026-12-03 (the others), MPC Live III, MPC 3.10.0. The synth's track had
input "All Ports" and monitoring In. OB-Xd and Odin 2 had the patch that loads with them.

| Synth | Pitch bend (BEND) | Mod wheel (CC 1) | Volume (CC 7) |
| --- | --- | --- | --- |
| AIR Fabric, preset "Awakening" | Yes, pitch | Yes, a small vibrato | Yes, level |
| OB-Xd, default patch | Yes, pitch | Yes, vibrato | No |
| Odin 2, "Init Patch" | Yes, pitch and brightness | No | No |
| Dexed, patch "SAW EM UP" with its own LFO pitch depth set to 0 | Yes, pitch | Yes, vibrato | No |

Fabric also follows expression (CC 11) and 14-bit CC 7, but not brightness (CC 74) or resonance (CC 71) in this
preset. Dexed's default patch fades out within a second, so the test used a patch that holds its level. None of
OB-Xd, Odin 2 and Dexed reacted to aftertouch.

## Move any parameter with MPC's MIDI Learn

MPC's MIDI Learn links an incoming MIDI CC to an automatable parameter of a plugin on a track. With it, a destination
of this plugin moves a parameter of another plugin. An example is the filter cutoff of a synth. MPC's MIDI Learn uses
7-bit values only, so the parameter moves in 128 steps.

Read these two facts first:

- No parameter of this plugin is the output. Each destination sends a MIDI CC through the plugin's MIDI port. MIDI
  Learn links that CC to the parameter of the other plugin. The outputs "+ D1 Mod" to "+ D4 Mod" are not for MIDI
  Learn. They are for Mod Runner 1985.
- The MIDI Learn row belongs to the track of the plugin that you want to move. SOURCE is that track. TARGET is the
  parameter of its plugin. Do not pick the track of this plugin.

Before you start, make sure that no other control changes during step 10. While LEARN is on, MPC adds each parameter
that changes to the row as an extra target. The row shows only the first target.

1. In MPC's Preferences, MIDI / SYNC, switch on CONTROL for "Super Wavetable LFO Turbo Out". MIDI Learn hears only
   ports with CONTROL on.
2. Open MIDI Learn (MPC's menu, second page). Tap "+" to add a row.
3. Set SOURCE to the track of the plugin that you want to move, for example the synth's track. Do not pick the track
   of this plugin.
4. Set TARGET to the parameter that you want to move, for example the synth's cutoff.
5. On this plugin's DEST tab, turn on only the destination that you want to learn. Make sure that at least one of
   its pads on Route is lit.
6. Set that destination to 7-BIT. Give it a CC number that the other plugin does not use itself, for example CC 102.
   If the other plugin reacts to the CC by itself, MPC adds it as an extra target in step 10.
7. Switch MIDI OUT on. It is on the Route sub-page.
8. If SYNC is TEMPO, set it to FREE (LFO tab). In TEMPO this plugin sends nothing while the transport is stopped,
   and PLAY ends LEARN. In FREE it sends while stopped.
9. In MIDI Learn, tap the row so that it is selected (red frame).
10. Tap LEARN. When the row shows TYPE "Abs CC", CH and DATA, tap LEARN again.
11. If you set SYNC to FREE in step 8, set it back to TEMPO. Turn on the other destinations again if you need them.

The row is saved in the project. The CONTROL switch is saved in MPC's settings, not in the project.

If a row moves more than its target, delete the row and make it again.

While you hold MPC's SHIFT button, MPC does not apply MIDI Learn rows. The target stands still at its value, and it
moves again when you release SHIFT. This plugin keeps sending during that time, so the cause is MPC, not this plugin.
If a target must not stop, route the destination with Mod Runner 1985 in place of MIDI Learn. A Mod Runner route
keeps moving its target while SHIFT is held. See "The Mod outputs" below.

## The Mod outputs

The plugin has four outputs: "+ D1 Mod", "+ D2 Mod", "+ D3 Mod" and "+ D4 Mod". These outputs are for Mod Runner
1985, not for MPC's MIDI Learn. Each output is the value of its destination as a number from 0 to 1:

- The value is after DEPTH, CENTER, Curve, Min, Max and Quantize, before the MIDI format rounds it.
- With Freeze on, the output holds its value.
- The value changes once for each audio block of MPC.
- The output follows the destination's ON pad. With the pad off, the output holds its last value.
- The output does not follow MIDI OUT. With MIDI OUT off, the Mod outputs keep running.
- The "+ " at the start makes the four outputs sort first in a list sorted by name.

The outputs are not automatable. So MPC's MIDI Learn list does not show them, and Mod Runner's HEARD list does not
show them. In Mod Runner, pick them from the full parameter list of the plugin. See
the manual of Mod Runner 1985.

## Q-Links

Each sub-page has its own Q-Link bank:

| Sub-page | Q-Links, in order |
| --- | --- |
| LFO | Table, Position, Rate, Phase, Sync, Reset |
| Shape | Skew, Smooth, Reverse |
| Steps | Steps |
| Scan | Scan, Scan Mode, Scan Cycles, Scan Range, Scan Shape |
| Random | Random Amount, Random Variance |
| Route | The 16 pads: one column of Q-Links for each lane, A to D, and D1 to D4 from the top. A turn past the middle of the knob switches the pad. |
| Dest 1 to Dest 4 | Of that destination, in all four views. Center, Depth, Curve, On: Q-Links 1 to 4. Phase, Position, Rate, Freeze: 5 to 8. Min, Max, Min/Max Mode: 9 to 11. Quantize, Quantize Span: 13 and 14 (version 0.5.7). 12, 15 and 16 are empty. A Q-Link also turns a control of a view that does not show. |
| MASTER | Level, Velocity to Level, Spread, Freeze (version 0.5.9) |
| SETUP | none |

On the Reset Q-Link, one turn gives one reset. Turn events less than 0.4 seconds apart count as one turn.

On a Q-Link, an option list such as SYNC or SCAN MODE moves one option at the start of a turn. 0.2 to 0.3 seconds
after the turn stops, MPC lights the key of the new option. Since version 0.5.3 this is also true for SCAN, SCAN MODE,
SCAN CYCLES and SCAN SHAPE. Before 0.5.3, MPC kept the old key of these four lit, and a tap on that key did nothing.
The Quantize and Quantize Span of each destination (version 0.5.7) work in the same way.

MIDI OUT has no Q-Link. Tap it on the Route sub-page.

## The quiet screen

Most of the plugin's parameters exist only to draw its own page. While the plugin page is not on MPC's screen, these
parameters stand still. The windows and the text readouts stop, and the plugin does no drawing work.

The MIDI output, the Mod outputs, the phase, the scan and all settings keep running. When the page is on the screen
again, the animation starts again.

The plugin cannot ask MPC whether its page is on the screen. It finds out from what MPC reads: MPC reads a part of the
page only after that part changed, and only if the screen shows it. So a page that shows can look hidden to the
plugin when the only parts that change are not on the screen. In version 0.5.4 this happened with TRACE OFF or PAUSE
on the LFO tab, and on a Dest page whose VALUE changed slowly. The window stayed empty after a tap on LIVE, until a
tap on SYNC drew it again.

Version 0.5.6 replaces 0.5.5. Version 0.5.5 was a test build and was not released. Since version 0.5.6:

- Any read by MPC wakes the page. A change of tab makes MPC read the new tab, so the animation starts again at once.
- A tap on LIVE, PAUSE, OFF or RESET starts the animation again at once.
- While the page is not on the screen, the screen parameters stand still. The plugin reports none of them. So MPC's
  MIDI Learn adds no screen parameter as an extra target.

One gap stays. Take a Dest page with TRACE OFF or PAUSE, and a VALUE that changes less often than about every 1.5
seconds. That page can look hidden to the plugin, and its VALUE text then stops. A change of tab starts it again.
The MIDI output and the Mod outputs do not stop. The meters of the MASTER tab stop too (version 0.5.9): they show
the Mod outputs only while the page shows, and the plugin reports nothing for them while it is closed.

## What the project saves

The project saves every setting, the FREE phase and TRACE. This includes the Route pads and the lane channels.

A project from before 0.5.9 loads with LEVEL at 100 %, VELOCITY at 0 % and SPREAD at 0, so it sends as before.

A project from before 0.5.8 loads with the controls of the TRIG tab at their defaults (except TRIGGER MODE, which it
saved before), so it sends as before.

A project from version 0.5.0 to 0.5.6 has one Quantize and one Quantize Span for all four destinations. Version 0.5.7
loads them into each destination, so the project sends as before. A project from 0.5.7 has a Quantize for each
destination and loads those. SEMI loads on each destination. On a destination that is not BEND it acts as OFF, as
before.

A project from before 0.5.0 loads with the controls of the Shape, Steps and Random sub-pages and Quantize at their
defaults, so it sends as before.

A project from before 0.4.4 loads with the new controls at their defaults, so it sends as before. RETRIGGER Off loads
as Trigger Mode Free, and RETRIGGER On loads as Retrig. Version 0.4.3 can open a project from 0.4.4. It ignores the
new controls.

Version 0.4.3 removed the CHANNEL of each destination: the lanes are the only routing now. A project from before 0.4.3
in which no pad is lit loads like this: lane n takes the saved CHANNEL of destination n, and the pad of destination n
on lane n lights. So each destination sends on its old channel, as before. A project from before 0.4.3 with at least
one lit pad loads as saved. In it, a destination with no lit pad sends nothing.

A project from before Route (before 0.4.0) has no pads, so it loads as above: each destination on its own lane, on its
old channel.

A project from version 0.1.0 had one destination. The plugin loads it into destination 1, on lane A with its old
channel. A project from version 0.3 had one Scan list. The plugin loads it into SCAN and MODE.

Earlier versions called the MIDI OUT button OUTPUT. An older project keeps its saved OUTPUT setting as the MIDI OUT
setting.

## Parameter lists in MPC

The plugin has 727 parameters:

- 138 controls with plain names, for example "Table", "D1 Depth", "Scan Cycles", "D1 Lane A", "Lane A Channel",
  "D1 Min", "Random Seed", "Scan Seed", "D1 Quantize", "Delay" and "Level". All of them except MIDI Out are automatable, so
  MPC's MIDI Learn can use them.
- The 4 Mod outputs "+ D1 Mod" to "+ D4 Mod".
- 585 screen parameters. Their names start with "~ Not a mod source: try D1 Mod.". They only draw the plugin's page.
  They are not automatable, and Mod Runner hides them. Do not route them.

Version 0.4.3 removed 82 parameters: the CHANNEL of each destination and its keys, and parameters that the page did
not use. So the numbers of the parameters from number 16 on moved. MPC stores recorded automation, MIDI Learn rows
and Q-Link assignments by number. Those that you made with version 0.4.2 or older do not carry over: they now move
other parameters, or none. Make them again. Mod Runner sees a new parameter count and asks for PROFILE again. Make its
routes from this plugin again.

Version 0.4.4 adds 39 parameters at the end, numbers 599 to 637. The numbers 0 to 598 did not move, so automation,
MIDI Learn rows and Q-Link assignments from 0.4.3 still work. Number 503 was Retrigger and is now Trigger Mode.
Mod Runner sees a new parameter count and asks for PROFILE again.

Version 0.5.0 adds 22 parameters at the end, numbers 658 to 679: 11 controls (Reverse, Skew, Smooth, Steps, Random
Mode, Random Kind, Random Amount, Random Variance, Random Steps, Random Seed and Quantize Span) and 11 screen
parameters. The numbers 0 to 657 did not move. Mod Runner sees a new parameter count and asks for PROFILE again.

Version 0.5.2 adds 4 parameters at the end, numbers 680 to 683: the control Scan Seed (680) and 3 screen parameters
(its - and + keys, and a key that the plugin sets to show CYCLES or SEED on the Scan sub-page). The numbers 0 to 679
did not move. Mod Runner sees a new parameter count and asks for PROFILE again.

Version 0.5.7 adds 24 parameters at the end, numbers 684 to 707. For each destination: the controls Quantize and
Quantize Span (D1 at 684 and 685, D2 at 690 and 691, D3 at 696 and 697, D4 at 702 and 703), and 4 screen parameters
(the - and + keys of LEVELS and two rows of QUANTIZE keys). The numbers 0 to 683 did not move. The global Quantize (633)
and Quantize Span (676) keep their numbers but are screen parameters now, named "Quantize (0.5.6)" and "Quantize Span
(0.5.6)" inside the warning. If MPC plays old automation of them, it sets all four destinations. A MIDI Learn row that
you made for them with 0.5.6 or older: make it again with D1 Quantize to D4 Quantize. Mod Runner sees a new parameter
count and asks for PROFILE again.

Version 0.5.8 adds 16 parameters at the end, numbers 708 to 723: the 9 controls of the TRIG tab (Repeats 708, Trigger
Notes 709, Trigger Note 710, Reset Quantize 711, Delay 712, Fade 713, Cycle Reset 714, Bars 715 and Delay Mode 716)
and 7 screen parameters (the keys of Repeats and Trigger Note, and the TRIG page keys). The numbers 0 to 707 did not
move. Mod Runner sees a new parameter count and asks for PROFILE again.

Version 0.5.9 adds 3 parameters at the end, numbers 724 to 726: the controls Level (724), Velocity to Level (725) and
Spread (726) of the MASTER tab. It adds no screen parameter. The numbers 0 to 723 did not move. The new MASTER tab
comes before SETUP, so SETUP is now the fifth tab. SETUP has no Q-Links, so no Q-Link bank changes its place. Mod
Runner sees a new parameter count and asks for PROFILE again.

Version 0.6.0 is the first public version. It adds no parameter and changes no control. It is built with a newer
version of the porting kit. The MIDI Learn steps now say to set SYNC to FREE while you learn.

Version 0.6.1 adds no parameter and changes no control. It keeps your last TRACE choice in the folder `prefs` of the
plugin folder, which the installer keeps when you upgrade or uninstall. The upgrade from 0.6.0 to 0.6.1 still loses the
TRACE choice of 0.6.0, because 0.6.0 kept it in a file that the installer does not keep.

## Known limits

- The controls of 0.4.4 have no tile on the plugin page yet. See [Controls without a tile](#controls-without-a-tile).
- In FREE with NOTES at ONE NOTE, the TRIGGER NOTE keys still show over the grey NOTES panel. FREE ignores them.
- The plugin runs only on Gen2 MPC hardware (aarch64). It was tested only on the MPC Live III with MPC 3.10.0.
- TEMPO needs a song position and a tempo from MPC. Without them the LFO holds its last value, and CYCLE says so.
- In device tests, a MIDI track with input monitoring on did not play its recorded CC while the track was armed.
- In device tests, MPC sent CC 64 with value 0 at each Stop. This message comes from MPC, not from the plugin.
- A DIN MIDI cable carries about 1000 messages a second. Four NRPN destinations at MAX RATE 100 send up to 1600.
  Route lanes multiply this: each lane of a destination is one more copy of each message. Four NRPN destinations on
  four lanes each at MAX RATE 100 send up to 6400.
