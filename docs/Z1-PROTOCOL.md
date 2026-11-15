# Makera Z1: what z1mba reads, and what was tested

Tested 2026-11-12 on a Z1 (`Makera_Z1_000000`, firmware 1.1.3.0.1.13) with `tools/z1probe.py`
running on two Linux PCs on the same LAN, and Makera Studio connected over Wi-Fi from a Windows
laptop. Machine name and addresses below are placeholders. The Studio session is replayed by
the tests from `tests/fixtures/studio-session.txt` (anonymised). Test jobs: `gcode/`.

## Results

- **The Z1 serves several TCP clients at once on port 2222.** A client holding the connection
  (1 s polls) kept every reply while a second machine connected, queried and left, three times.
  With Studio connected, 90 of 90 polite polls (connect, `?`, close, every 4 s) were answered,
  connect time median 13 ms, max 70 ms. Studio's console, jogging, two uploads and two jobs,
  including two tool changes, showed no errors. The "one client at a time" belief from BitCue
  and the community does not hold on this firmware.
- **The UDP busy flag is always 0**, also with Studio connected. Ignore it.
- **The UDP announcement carries the live state**: `Makera_Z1_000000,192.168.1.50,2222,0,Idle`,
  once a second and again on every change (`Idle`, `Run`, `Tool` seen). It caught both tool
  changes, including a 3.5 s one that the 4 s TCP poll missed. It is the trigger; TCP fills
  in the details.
- **Framed protocol only.** `86 68 | len | type | payload | CRC-16/XMODEM | 55 AA`, `?` as
  type `0xA1`, reply type `0x81`. Plain-text `?` was not needed and is untested.

## Status reply, as seen

```
<Idle|MPos:-1.0000,-1.0000,-1.0000,0.0000,0.0000|WPos:178.1910,37.8360,43.4366,-90.0000,0.0000
|F:0.0,2000.0,100.0|S:0.0,10000.0,100.0,0,22.1,22.9,0,0,0,0|T:4,1.423,-1|L:0, 0, 0, 0.0,100.0
|C:3,1,0,1|E:0,0,0,40,7610|OTA:0,0>
```

- `T:active,tool_length_offset,wanted`. `wanted` is `-1` until the first M6 of a job, then
  holds the last requested tool and is not reset. Only trust it in state `Tool` or right after
  it changes.
- `P:line,percent,seconds` is present only while a file is loaded/playing. The percentage is
  bytes read into the planner, so a small file shows 58-89 % from the first second. Useless for
  short jobs. `line` is the 1-based file line (comments count) of the last *motion* block run:
  it follows `G0`/`G1` lines but does not move on `G4` or `M6`, and jumps to the last line at
  the end. That is why it "stayed at 7" through the tool-change job: no move comes after
  line 7 there. See [Job file](#job-file-wi-fi-board-frames).
- `Idle` with a `P:` field means a job is loaded but stopped, e.g. during a dwell. `Idle`
  alone does not mean "no job".
- `MPos` reads `-1,-1,-1` (machine clearance position) also after moves. Use `WPos`.
- `E:` and `OTA:` are not in BitCue's or the firmware's field lists. Meaning unknown.

## A tool change, step by step (z1mba-toolchange.nc, `T2 M6`)

| Time | State (TCP) | UDP | `T:` | `P:` seconds | What happens |
|---|---|---|---|---|---|
| 06:41:04 | Idle | | `4,1.423,-1` | 5 | dwell before the change |
| 06:41:08 | Run | | `4,1.423,2` | 9 | M6 starts, head moves to the change position. **Wanted tool known here** |
| 06:41:15 | | Tool | | | stopped, beeps, Studio pops up its tool-change prompt |
| 06:41:16-20 | Tool | | `4,1.423,2` | 16, 16 | waiting for the front button; job clock stopped |
| 06:41:20 | | Run | | | button pressed |
| 06:41:24 | Run | | `-1,1.423,2` | 20 | measuring the new bit on the tool sensor |
| 06:41:32 | Run | | `2,1.380,2` | 28 | T2 active, new length offset |

The second change (T4) did the same; `Tool` lasted 3.5 s (06:42:00-06:42:03). The same
physical bit measured 1.423, 1.380 and 1.379 mm.

## Consequences for z1mba

- Listen on UDP 3333 for state changes. On `Run` → `Tool`, or on any change, poll TCP
  straight away for `T:` and `P:`, then keep polling every few seconds while a job is loaded.
- Show the bit to load as soon as `T:` names a new wanted tool. That's a few seconds before
  `Tool`.
- Several clients can poll at once, so z1mba and the ha-makera-z1 integration can both poll
  without locking out Studio.

## Console commands (firmware 1.1.3)

Sent as a `CTRL_MULTI` (0xA2) frame with the command line and a newline; the reply comes
back as `NORMAL_INFO` (0x90) text, or `LOAD_INFO` (0x83) + `LOAD_FINISH` (0x84) for
listings. `tools/z1probe.py send IP <command>` tries one (read-only commands only).

| Command | Result |
|---|---|
| `version` | `version = 1.1.3.0.1.13` |
| `ls /sd/gcodes`, `ls -s ...` | the files, with size and date (`LOAD_INFO`) |
| `md5sum <file>` | the file's MD5 |
| `cat <file> [lines]` | `File not found` for every file, even ones `ls` lists |
| `progress` | `error:Unsupported command - progress` |
| `download <file>` | no answer: in `CTRL_MULTI` it goes to the motion controller, whose `download_command` is empty. Send it as `FILE_START` instead (below) |

## Job file (Wi-Fi board frames)

Tested 2026-11-15, same Z1 and firmware (1.1.3.0.1.13), with `tools/z1probe.py jobfile` and
`head`, and a one-connection logger sending `?` every second and `0xB7` every 5 s while
Studio played `z1mba-toolchange.nc` (the 14-line version on the card). The Wi-Fi board
answers these frame types itself; the motion controller never sees them.

**Which file is playing: `0xB7` (JOB_FILE).** Send an empty `0xB7`; the reply is a `0xB7`
frame `path|md5`, or `|` when nothing plays. It named the file from the first status of the
job (`/sd/gcodes/z1mba-toolchange.nc|dc5a9cb0…`) and went back to `|` in the same second
that `P:` disappeared.

**Download: `0xB0`..`0xB5`, stop-and-wait.**

| Step | Send | Reply |
|---|---|---|
| start | `0xB0` FILE_START, `download <path>\n`, spaces in the path as `0x01` | `0xB1` FILE_MD5 with the md5; `0x91` (REFUSED) when another client is transferring or there are too many clients |
| size | `0xB2` FILE_VIEW, empty | `0xB2`: u32 BE packet count (then the packet size, 8192) |
| data | `0xB3` FILE_DATA, u32 BE sequence from 1 | `0xB3`: u32 BE sequence + up to 8192 bytes |
| end / cancel | `0xB4` FILE_END / `0xB5` FILE_CAN | |

- Idle: `head` read the first packet of a 108 KB file (14 packets) with its whole `;@MKR`
  header, tool names, types and diameters included.
- During the job: the download of the playing file worked, and its `FILE_MD5` matched the
  md5 from `0xB7`. The job was not disturbed.
- Not seen here, from the makera-z1-pendant project: one transfer at a time across all
  clients, a transfer is dropped after 9 s idle, the board takes about 3 clients, and copies
  under `/sd/gcodes/.lz/` are QuickLZ-compressed (they start with `00 00`).

**The tool-change job, line by line.** File lines: 6 `G1 X-10`, 7 `G1 X10`, 8 `G4 S5`,
9 `T2 M6`, 10 `G4 S5`, 11 `T4 M6`, 12 `G4 S5`, 13 `G90`, 14 `M2`.

| Time | State | `P:` | `T:` | |
|---|---|---|---|---|
| 09:58:45 | Run | `0,75,1` | `4,1.377,-1` | job starts |
| 09:58:47 | Run | `6,75,3` | | line 6 |
| 09:58:48 | Run | `7,75,4` | | line 7 |
| 09:58:49 | Idle | `7,75,5` | | dwell, line 8 |
| 09:58:54 | Run | `7,79,10` | `4,1.377,2` | `T2 M6`: percent moves, line does not |
| 09:59:03 | Tool | `7,79,19` | | waiting for the button; clock stops at 19 |
| 09:59:18 | Run | `7,79,29` | `2,1.388,2` | measured |
| 09:59:40 | Run | `7,83,52` | `2,1.388,4` | `T4 M6` |
| 10:00:23 | Idle | `14,100,91` | `4,1.385,4` | `M2`, last line |
| 10:00:24 | Idle | (none) | | job over, `0xB7` says `|` |

The read-ahead stops at each `M6`, so `percent` steps 75 → 79 → 83 → 100 as the changes
pass.

## Progress

`P:lines,percent,seconds` comes from the job Studio streams to the Z1: `percent` is the
bytes received out of the file size (`played_cnt` in the firmware), and the Z1 buffers up
to 224 lines ahead. On a short file it is high from the first second; on a long one it
follows the cutting. The job clock stops while the Z1 waits in `Tool`.

With the file's line count (download it once per md5, count `\n`), `line * 100 / total` and
`seconds * (total - line) / line` give progress and time left that do not run ahead of the
cutting. `line` only moves on motion blocks, so it lags through long dwells and tool changes.

## Not tested yet

- Alarm states and the `H:` field, pause/hold, a job that runs for minutes (and how well
  the time left from `percent` holds up on one).
- Firmware versions other than 1.1.3.
- `line` against the file's line count on a long job, near its end in particular, where
  `percent` reaches 100 % before the last lines run.
- A `0x91` refusal and the 9 s transfer timeout on this Z1.
