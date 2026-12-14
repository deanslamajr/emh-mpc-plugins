# emh-mpc-plugins

Native VST2 plugins by EMH for the Akai MPC Live III. They run inside MPC's own plugin host on Gen2 MPC hardware
(aarch64). They are built with the [Open MPC porting kit](https://github.com/open-mpc/mpc-vst-plugins).

## The plugins

| Plugin | Folder | Version | Manual |
| --- | --- | --- | --- |
| Super Wavetable LFO Turbo | `plugin/swlt/` | 0.6.0 | [plugin/swlt/README.md](plugin/swlt/README.md) |

Super Wavetable LFO Turbo is an LFO with 26 wavetables. One cycle can last up to about 3 years. It makes no sound.
It sends four destinations as MIDI (7-bit CC, 14-bit CC, NRPN or pitch bend) through its own MIDI port. It was
tested on the MPC Live III with MPC 3.10.0.

To install the plugin on an MPC, use the community catalog. The manual tells you how.

## Layout

| Path | What it is |
| --- | --- |
| `core/` | The LFO engine in plain C, with its offline tests (`core/test.sh`) |
| `plugin/swlt/` | Super Wavetable LFO Turbo: the plugin, its skin, its tests and its manual |
| `plugin/swlt/skin/` | The skin. `make_skin.py` writes `plugin/swlt/layout.conf` and the pictures in `skin/art/`. |
| `plugin/kit-patches/` | Local patches to the porting kit |
| `plugin/prep_kit.sh` | Makes `build/kit`, a patched copy of the porting kit. The kit checkout does not change. |
| `tools/` | The checks that `plugin/swlt/build.sh test` runs |

## Build and test

You need:

- Docker, with Linux arm64 and x86-64 containers (Docker Desktop on a Mac runs both)
- Python 3 with numpy
- a C compiler on the host (the core tests run on the host first)
- a clone of the porting kit at commit `346b8682`

```sh
git clone https://github.com/open-mpc/mpc-vst-plugins.git
git -C mpc-vst-plugins checkout 346b8682
export MPC_VST="$PWD/mpc-vst-plugins"   # default: ../mpc-vst-plugins next to this repository

plugin/swlt/build.sh        # device build: plugin/swlt/build/aarch64/super_wavetable_lfo_turbo.so and the skin
plugin/swlt/build.sh test   # all offline tests (run it after a build)
```

`plugin/prep_kit.sh` stops if the kit is at another commit or has local changes in `tools/` or `wrapper/`. The
patches were made for that one commit. To try another commit, set `KIT_ANY=1`.

The demo generator and its test are not in this repository. `build.sh test` says "skipped" for that step.

## Licence

MIT, see [LICENSE](LICENSE). The skin font Chakra Petch is under the SIL Open Font License, see
`plugin/swlt/skin/fonts/OFL.txt`.
