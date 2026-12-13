# z1mba todo

## Now
- [x] Probe the Z1: multi-client, UDP state, tool-change sequence (docs/Z1-PROTOCOL.md)
- [x] ESPHome component: UDP listener, status polls, tracker, entities; native tests
- [ ] Hardware test on our kit (Freenove S3 + WeAct 2.9"), simplest first, each against the gcode/ air jobs:
  - [x] 1. `z1mba-host.yaml` on a PC (no ESP32)
  - [x] 2. `z1mba-standalone.yaml` without its `screen:` line: the ESP32 alone, logs + status page next to z1probe
  - [x] 3. `z1mba-standalone.yaml` with the 2.9" screen (idle with T4 tested; tool change and alarm still to see on the panel)
  - [ ] 4. `z1mba.yaml`: the screen plus Home Assistant
- [ ] Home Assistant: notification automations (tool change with the bit, alarm, job done)

## Next
- [x] Choose the screen: 2.9" WeAct e-paper, black/white/red (296x128)
- [x] E-paper package: tool-change screen, red for "act now", redraw as soon as the wanted bit holds
- [x] Open for other screen sizes: layout from the display's size, tested natively at a few e-paper sizes (only the 2.9" ships and is tested on hardware)
- [x] Runs without Home Assistant: HA is a package; standalone config with a status page
- [x] On the real 2.9" (step 3): pins, colours, refresh time (fast refresh, 19.5 s -> 5.5 s)
- [ ] Fonts that read across the room, from the machine
- [ ] Offer `fast_refresh` upstream to ESPHome's epaper_spi, then drop components/z1_epaper
- [x] Quick refresh without red: the old picture in the red RAM and our own waveform, 1.15 s and no flash (tested on the 2.9")
- [x] Colour by cost: red only for alarm, job done, a tool change (the band only, since 0.8.0) and a bit-list warning; hold black and white (black band, the bit to load white in a black box; no inverted screens or red on black: hard to read); job clock and time left by the minute
- [ ] See on a real job: quick refreshes while running and at a tool change, full ones for done and alarms
- [x] Bit type pictogram (flat, single flute, ball, bull nose, corn, V-bit, chamfer, drill, thread mill, probe, laser) next to the number
- [ ] Screen preview on the host build (ESPHome `sdl` display) to see the real fonts without hardware
- [x] Bit type and size per T-number from the job file's tool table (Makera ;@MKR|TOOL and Fusion comments), on the screen and as HA text sensors
- [x] Job file from the Z1: which file plays (0xB7), download once per md5 and count its lines; progress and time left by lines
- [x] "Almost done" instead of a rounded-up "5 min left" when less than one step is left
- [x] Progress bar and time left on a long job (from `P:`), and as HA sensors
- [x] Tool change screen from the moment the Z1 names the bit, through the measuring
- [ ] Check the time left on a real long job (now by lines)
- [x] Screen redesign: state band (white idle, black busy, red needs you), the bit, useful lines per state, job done screen, clock times (SNTP), overrides in red; no logo on the screen (Ready + last job when idle, "since" when offline)
- [ ] See on the panel: hold/pause, job done, an override, an alarm
- [ ] Bit names/types shared with cnc-facing's catalogue (flat, ball, engraving, corn, drill, chamfer)
- [-] ~~Tool-change screen in the bit's colour~~ dropped: e-paper, and type + size as text says more than a colour
- [ ] Test: alarm and H: codes, pause/hold, a long job, `progress` (file name, time left)
- [x] Job plan: "next T3 in 15 min" from the M6 lines, "soon" (and a redraw) under one step; Next tool change sensor
- [x] See on the panel: the pictograms and bit names with gcode/z1mba-bits.nc
- [ ] See on a real job: "next T3 in N min" and the time left by lines
- [x] From BitCue: progress bar split per bit, "Change 2 of 4", "then T5 in 10 min" / "last bit", the bit to load first at a tool change
- [ ] See on the panel: the split progress bar and "Change n of m" on a multi-bit job
- [ ] Bit life in Home Assistant (cut time per bit)
- [x] Bit list: fixed tool numbers per bit (from the parts inventory), checked against each job's tool table; warning on the screen and a Bit check entity
- [ ] See on the panel: a job with a wrong T-number (bit list warning)

## Logo
- [ ] Zimba silhouette from open elevation data (pick the viewing direction), simplified SVG
- [ ] Use it on the boot screen, README and HA device
- [ ] Mill it on the Z1: V-bit outline, raised silhouette, or 3D relief

## Upstream / elsewhere
- [ ] ha-makera-z1: offer a PR exposing the wanted tool (T: third field)
- [ ] cnc-facing checker: `G4 S10` is read as spindle speed S10 (false rpm-low warning)
