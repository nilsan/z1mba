# z1mba

<img src="assets/logo/z1mba-mark.svg" alt="The Zimba's silhouette" width="280">

[![build](https://github.com/nilsan/z1mba/actions/workflows/build.yml/badge.svg)](https://github.com/nilsan/z1mba/actions/workflows/build.yml)

**Z1 Multi-Bit Assistant.** An ESP32 that follows a [Makera Z1](https://www.makera.com/)
desktop CNC over the LAN and tells you which bit to load at a tool change, on its own
e-paper screen and, if you use it, in Home Assistant.

Named after the Zimba (2643 m) in Vorarlberg, Austria, "the Matterhorn of Vorarlberg",
with a 1 for the Z1. The logo is its skyline as seen from the Saulakopf.

z1mba takes the idea of [BitCue](https://github.com/journeyonlabs/bitcue), a Raspberry
Pi job screen for the Z1, to a cheap ESP32 running [ESPHome](https://esphome.io), and
can hand notifications to [Home Assistant](https://www.home-assistant.io). See
[Credits and inspiration](#credits-and-inspiration).

> **Written with Claude.** The code, tests and docs in this repository were written by
> [Claude Code](https://claude.com/claude-code), Anthropic's AI coding agent, working with
> the author: the author sets the direction, runs the tests on a real Z1 and reviews what
> goes in. Treat it like any other young open source project and check it against your own
> machine.

> **Status: early.** The component is tested against a real Z1 (as a Linux program) and
> compiles for the ESP32-S3, but has not run on ESP32 hardware yet. The screen layout is
> tested at every preset size, but has not been on a real e-paper yet. Not affiliated with
> Makera.

## How it works

The Z1 talks to the LAN in two ways, and z1mba listens to both. Details, test logs and a
step-by-step tool change are in [docs/Z1-PROTOCOL.md](docs/Z1-PROTOCOL.md).

- **UDP 3333 announcement**, once a second and on every change:
  `Makera_Z1_000000,192.168.1.50,2222,0,Tool`. The last field is the state. This is the
  trigger: it arrives the moment the machine stops for a tool change.
- **TCP 2222 status query** (`?` in a binary frame): the bit in the spindle, the bit it
  wants, job time, alarm reason. z1mba connects, asks and disconnects: right away when the
  UDP state changes, then every 1 s around a tool change, 2 s during a job, 10 s when idle.

On firmware 1.1.3 the Z1 serves several clients at once, so z1mba, Makera Studio and the
[ha-makera-z1](https://github.com/Kannix2005/ha-makera-z1) integration can all poll at the
same time. Tested with uploads, jobs and tool changes from Studio while z1mba-style polls
ran: 90 of 90 answered, no errors in Studio.

**Read-only.** z1mba sends the status query, and while a job runs it asks the Z1's
Wi-Fi board which file is playing and downloads that file once to read its lines, the
bits in its tool table and where the tool changes are (only when its md5 is new; it
backs off if Studio is transferring a file). It cannot
move the machine, start or stop a job, or change a setting.

## Home Assistant entities

Optional: see [Without Home Assistant](#without-home-assistant).

| Entity | Meaning |
|---|---|
| State | Idle, Running, Tool change, Hold, Paused, Alarm, Homing, Sleep, Offline |
| Tool / Next tool | the bit in the spindle; the bit the machine wants (empty when none is pending) |
| Tool name / Next tool name | the bit's name from the job file's tool table (empty without one); the next one is the pending bit, or the job's next tool change |
| Next tool change | seconds to the job's next tool change by its lines; 0 during one |
| Bit check | the job's bits against your [bit list](#bit-list): `OK`, or what differs (`T22 Flat 3.175 mm, list: Corn 2 mm; T64 not listed`); empty without a list |
| Tool change | on while the machine waits for the front button |
| Job active, Job time | a file is loaded; seconds of machining (the clock stops at a tool change) |
| Job progress, Time left | from the line the job is on out of the file's lines (see [Screen](#screen)) |
| Alarm, Alarm reason | e.g. Cover open, Emergency stop |
| Online, Machine IP, Tool length, WiFi signal | diagnostics |

Notifications ("Load T3", "Alarm: cover open", "Job done") are ordinary Home Assistant
automations on these entities.

## Hardware

- An ESP32 with Wi-Fi. The config is for a Freenove ESP32-S3-WROOM Lite (N8R8); its PSRAM
  is there for a screen. Power it from any USB charger: the Z1 has no usable 5 V outside
  the case.
- A WeAct 2.9" black/white/red e-paper (296x128, SPI), optional. See [Screen](#screen).

No wiring to the Z1 is needed.

## Screen

E-paper suits the job: the picture only has to change when the machine does, it is
readable in any light, and it keeps the last picture without power.

The screen is made to be read from across the room, and says what the machine is doing
by its look alone: a white band when idle, a black band while it runs or waits for you,
red when it is critical (an alarm) or done. Under the band the bit is the big text (white
in a black box when it is the one to load), and beside it, in black on white, what is
useful in that state. Small white text on black, and red on black, read poorly on
e-paper, so neither is used.

Red is kept for what matters most: an alarm, a finished job, and a bit that is not what
your bit list says. On a three-colour e-paper black and white redraw in about a second
without a flash, red takes 5.5 s (see below), so the everyday screens, tool changes
included, are black and white and can follow the machine by the minute.

| State | Look | Beside the bit |
|---|---|---|

| Idle | white | "Ready"; the last job, how long and when it ended |
| Running | black band, job clock (the whole job's cutting time) | time left, "next T3 in 15 min" (or "last bit"), "done about 15:10", the bit's size, spindle rpm; a feed or spindle override other than 100 %; a progress bar split where the bit changes |
| Tool change | red band, "Change 2 of 4" (or "Tool change"), "since 14:21" | the bit to load, white in a black box; what it is ("Drill 1 mm", or "Insert T2" without a tool table), "remove T4", what comes after ("then T5 in 10 min", "last bit") or "press the button"; after the button "measuring length" while the Z1 measures the bit on its sensor |
| Hold, Paused | black band | "Job paused", "resume on the Z1" |
| Job done | red band, the time it ended | how long it took as the big text ("1h47") on red, "cutting time", the bit in the spindle; stays until the next job, also while the Z1 sleeps and across a restart of the ESP (then without the time) |
| Alarm | red band | "!" on red, the reason |
| Offline, asleep | white | "Z1 offline" or "Z1 asleep", and since when (asleep after a job: Job done) |

Clock times come from the network (SNTP) and only change with the state, so they never
cost a refresh of their own. `tests/run.sh` with `Z1_SVG=dir` writes a picture of every
state at every size tested, and `esphome run z1mba-screens.yaml` shows them all on the
real display, one after another, each for 3 s (`z1_screen:` option `tour`); the log names
each one. The samples are in `components/z1/z1_screen_samples.h`.

z1mba is built and tested with one screen: the WeAct 2.9" black/white/red e-paper
(296x128), preset `screens/weact-2.9in-3c.yaml`. The layout is worked out from the
display's width and height (the big bit number beside the details on a wide screen, above
them on a tall or square one), and the native tests also draw it at a few other e-paper
sizes. Another screen should therefore mostly be a matter of copying the preset and
changing the platform to `epaper_spi` and the `model` (any model of ESPHome's `epaper_spi`
display), the size and the font sizes; `tests/run.sh` then draws every state at that size and fails if anything runs off
the edge or overlaps. Untested on real hardware, though: contributions welcome.

Pins are substitutions in the board package (`screen_clk`, `screen_mosi`, `screen_cs`,
`screen_dc`, `screen_reset`, `screen_busy`). Override them in your own config, or leave
the `screen:` line out to run without a screen.

The WeAct three-colour panel takes 19.5 s to refresh with ESPHome's own driver. The preset
uses `z1_epaper` instead (`components/z1_epaper`): the same driver, but before each
refresh it tells the panel's controller that it is hot, which makes it use its shortest
drive waveform. That brings a refresh down to 5.5 s, red included, for a white that is
slightly less white. `fast_refresh: false` on the display gives the normal refresh.

When neither the picture on the panel nor the new one has red (a running job, idle,
offline), `z1_epaper` refreshes quickly instead: it hands the controller the old picture
in place of the red one and a short waveform of its own that drives only the pixels that
change. That takes 1.15 s and does not flash. A picture with red (an alarm, a finished
job, a bit-list warning) and the one after it get the full 5.5 s refresh. On the WeAct
2.9" the quick refresh leaves next to no ghost, so there is no full refresh in between
unless you ask for one (`full_every: 20`). `quick_refresh: false` turns it off, and
`quick_frames` (default 25, about 20 ms each) is how long a changed pixel is driven.

When the job file has a tool table (Makera Studio, MakeraCAM, EasyTrace and Fusion 360
with Makera's post write one), the big bit gets a pictogram of its kind beside the number
(flat, single flute, ball, bull nose, corn, V-bit, chamfer, drill, thread mill, probe) and its
type and size in words.
"next T3 in 15 min" comes from where the file's `M6` lines are and the time per line so far;
a change less than one step away reads "soon", and the screen redraws for that. The same
lines give the job's bits in order: the tool change screen says which change it is
("Change 2 of 4") and what comes after it ("then T5 in 10 min", or "last bit": you can
walk away), and the progress bar is split where the bit changes, done parts solid, so the
job's bits and how far it is read at a glance. These ideas come from BitCue's screens.

The progress bar and the time left go by lines. When a job starts, z1mba asks the Z1
which file it plays and counts the file's lines; the Z1 reports the line of the last move,
so progress is that line out of the total, and the time left is the time per line so far
times the lines to go (from 30 s into the job). The line only moves on moves, so through
long dwells and tool changes the estimate runs high. The time left is shown in whole
minutes, rounded up, and "Almost done" below one. Until the file is counted, or for a
file that can't be (over 8 MB, or a compressed copy), they fall back to how much of the
file the Z1 has read, which follows the cutting on a long file only. The tool change screen comes up as soon as the Z1 names the next bit, a few
seconds before it stops for it, and stays through the measuring.

At boot the screen waits up to 20 s for the network and the Z1, so the first picture is
the machine rather than "offline". After that it redraws only when what it shows changes. A new bit, mode or alarm is drawn
once it has held for 1.5 s, and the job clock and time left at most once a minute, each a
quick refresh without a flash. The `z1_screen:` options `settle`, `calm_refresh` (default
1min) and `minute_step` (default 1) change this; for a display that flashes on every
refresh, `calm_refresh: 5min` and `minute_step: 5` keep it calm.

## Getting started

```sh
cp secrets.example.yaml secrets.yaml   # Wi-Fi and an encryption key
esphome run z1mba.yaml                  # first time over USB, then over Wi-Fi
```

Home Assistant finds the device through ESPHome. z1mba finds the Z1 from its UDP
announcement, so the shared config needs nothing about your machine.

`z1mba.yaml` is put together from packages, so the parts can be swapped one line at a time:

```yaml
packages:
  board: !include packages/board-freenove-s3.yaml      # the ESP32 and the screen's pins
  core: !include packages/core.yaml                    # the z1 component and its entities
  wifi: !include packages/wifi.yaml                    # Wi-Fi and encrypted OTA updates
  home_assistant: !include packages/home-assistant.yaml  # optional
  screen: !include screens/weact-2.9in-3c.yaml         # optional, any preset
```

For another ESP32 board, copy `packages/board-freenove-s3.yaml` and change the chip and
the pins.

### Without Home Assistant

z1mba does not need Home Assistant: the screen reads the machine directly. Drop the
`home_assistant:` line, and add `packages/web.yaml` for a read-only status page with the
same entities on `http://z1mba.local/`. `z1mba-standalone.yaml` is that config:

```sh
esphome run z1mba-standalone.yaml
```

Without the API, ESPHome also skips its "no Home Assistant connected" reboot, so the
device can run on a network with no HA at all. Updates still go over the air with the
encryption key from `secrets.yaml`.

### Your machine

Settings that belong to your machine go in a file of your own that git ignores
(`*.local.yaml`), on top of the shared config:

```yaml
# z1mba.local.yaml
packages:
  base: !include z1mba.yaml

z1:
  host: 192.168.1.50                 # pin the address (give the Z1 a fixed DHCP lease)
  machine_name: Makera_Z1_000000     # only follow this one, if there are several
```

With `machine_name:` set, `host:` is only where to start: when the Z1 gets a new DHCP
address, z1mba follows its announcement there. Without a name, a pinned `host:` stays put.

Then build and flash that file instead: `esphome run z1mba.local.yaml`.

### Bit list

Optional. In MakeraCAM you type each tool's T-number yourself, so you can give every bit
a fixed number: T32 is always the 3.175 mm single flute. Tell z1mba your numbers, and it
checks each job against them:

- at a tool change, and while the bit cuts, a red line when the job file names another bit
  than the list (`list: 1-flute 3.175`), or a number the list doesn't have
  (`not in the bit list`): a typo in the CAM;
- the **Bit check** entity says the same for the whole job, as soon as the file is read;
- a job file without a tool table still gets the bit's name and pictogram from the list.

The job file's type is often vaguer than the list's (Makera calls corn and single flute
bits "Flat End" and chamfers "Engraving"), so a flat end in the file agrees with a single
flute, corn or bull nose in the list; sizes must agree within 0.05 mm. V-bits and chamfers
are checked by angle and tip.

```yaml
# bits.local.yaml, included as a package from z1mba.local.yaml:
#   packages:
#     bits: !include bits.local.yaml
z1:
  bits_free_below: 10   # T1-T9 for one-off bits: no "not in the bit list"
  bits:
    - {t: 11, kind: drill, d: 1, name: "Twist drill 1 mm"}
    - {t: 22, kind: corn, d: 2}
    - {t: 25, kind: chamfer, angle: 90}
    - {t: 32, kind: single-flute, d: 3.175}
    - {t: 51, kind: v-bit, angle: 30, tip: 0.2}
```

Kinds: `flat`, `single-flute`, `ball`, `bull-nose`, `corn`, `v-bit`, `chamfer`, `drill`,
`thread-mill`. `d` is the cutting diameter in mm, `angle` the included angle.

To try it without an ESP32, run the same component as a Linux program on a PC on the same
LAN as the Z1. It logs state changes to the terminal:

```sh
esphome run z1mba-host.yaml
```

## Tools

- `tools/z1probe.py`: probe a Z1 from any computer, standard-library Python only. Listen
  for announcements, poll status, test what a second client gets, ask which file is playing
  (`jobfile`) and read a file's header (`head`). `--log runs/NAME.jsonl`
  writes JSON lines. `runs/` is ignored by git: raw logs name your machine and your LAN.
- `tools/make_fixture.py`: turn a probe log into an anonymised replay file for the C++
  tests. Machine names become `Makera_Z1_000000`, addresses `192.168.1.50` and up.
- `tools/make_logo.py`: the logo SVGs
  from a hand trace of the photo.
- `tools/screen_presets.py`: lists the screen presets for the layout test.
- `tools/make_bits_job.py`: writes `gcode/z1mba-bits.nc`, an air job with six tool changes
  (drill, corn, chamfer, single flute, ball nose, thread mill), a Makera tool table and a
  thumbnail, to see the bit names and pictograms on the screen.
- `gcode/`: air-only test jobs (no spindle, Z at the machine's clearance height): one with
  two tool changes, and `z1mba-bits.nc` with six named bits.

## Development

```
components/z1/           ESPHome external component
  z1_proto.h             frames, status and announcement parsing   (plain C++)
  z1_tracker.h           merges UDP + TCP, decides when to poll    (plain C++)
  z1_client.h            non-blocking UDP listener and TCP query   (POSIX sockets)
  z1_screen.h            what the screen says, the layout for any size, when to redraw  (plain C++)
  z1_component.*         ESPHome glue: loop(), entities
components/z1_screen/    ESPHome glue: draws z1_screen.h on any ESPHome display
components/z1_epaper/    epaper_spi's WeAct 2.9" driver: fast refresh (5.5 s, not 19.5 s), quick without red (1.15 s)
packages/                board, core, wifi, home-assistant, web, screen
screens/                 the e-paper preset (WeAct 2.9")
tests/                   native C++ tests; fixtures/ are real sessions, anonymised and replayed
docs/Z1-PROTOCOL.md      what the Z1 sends, as tested
```

```sh
tests/run.sh                                 # C++ tests, g++ with AddressSanitizer and UBSan
Z1_SVG=/tmp/z1 tests/run.sh                  # the same, plus an SVG of every screen and state
python3 -m unittest discover -s tools        # tool tests
uvx ruff check components tools              # lint
esphome compile z1mba.yaml                   # firmware
```

The logic is plain C++ with no ESPHome includes, so it builds and runs natively in
milliseconds. The screen draws through a small canvas interface: ESPHome's display on the
device, a recorder in the tests. The socket client uses POSIX calls, which ESP-IDF provides through lwIP, so
the same code runs in the tests against a fake Z1 on localhost.

Captured a new situation on your machine (an alarm, a pause, another firmware)? A probe log
of it, turned into a fixture, is the most useful contribution there is. See
[todo.md](todo.md) for what is planned.

## Credits and inspiration

z1mba builds on what these projects worked out and published. Its code is written from
scratch; the one thing taken over is the list of halt-reason codes from ha-makera-z1 (MIT).

- [BitCue](https://github.com/journeyonlabs/bitcue) by JourneyOn Labs (GPL-3.0): the idea
  of a tool-change screen in the bit's colour, a job bar split per bit, "change 3 of 4" and
  what comes after it, bit life per bit, and its notes on the Z1's
  status reply, frames and job tracking.
- [ha-makera-z1](https://github.com/Kannix2005/ha-makera-z1) by Kannix2005 (MIT): a Home
  Assistant integration for the Z1 that polls with short connections. It showed that polling
  alongside Makera Studio is practical.
- [MakeraZ1Firmware](https://github.com/MakeraInc/MakeraZ1Firmware) and
  [CarveraController](https://github.com/MakeraInc/CarveraController) by Makera: the frame
  format, the status fields and the tool-change commands, read from the source.
- The [Carvera Community](https://github.com/Carvera-Community) docs and controller, and
  [unofficial-makera-cli](https://github.com/MattRuhland/unofficial-makera-cli), for the
  UDP announcement and its state field.
- [cnc-facing](https://github.com/nilsan/cnc-facing), a facing-job generator and `.nc`
  checker for the Z1 by the same author: its checker caught the `T2 M6` word order in the
  test jobs, and its bit catalogue will feed the bit names and types.

## How it was made

z1mba is written with [Claude Code](https://claude.com/claude-code). The author decides
what to build, runs the machine tests (the Z1, its tool changes and Makera Studio) and
reviews the changes. Claude researched the Z1's protocol and the projects above, wrote the
probe, the component, the tests and the docs, and traced the logo. The "Results" in
[docs/Z1-PROTOCOL.md](docs/Z1-PROTOCOL.md) were observed on a real Z1; the rest of that file
says where each detail comes from.

## Logo

The logo is the Zimba's skyline from the Saulakopf, traced from a photo by Friedrich
Böhringer (CC BY-SA 2.5), so the logo files are CC BY-SA 2.5 too. Details and the variants
(filled mark, an outline for milling with a V-bit, a square icon) are in
[assets/logo](assets/logo/README.md).

## Support

z1mba is free and open source. If it saved you a walk to the machine or a broken bit, you
can [buy me a coffee on Ko-fi](https://ko-fi.com/nilsan). It is never expected, and always
appreciated.

## License

[Mozilla Public License 2.0](LICENSE).
