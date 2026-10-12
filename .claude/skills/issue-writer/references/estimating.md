# Estimating story points and size

An estimate is only useful if it means the same thing in two different tickets. The way to get
that is to compare against work this repo has already finished, rather than reasoning from scratch
each time - so the scale below is anchored on merged PRs, with the file and line counts they
actually landed. Place the new issue next to the closest anchor and take its number.

Points are Fibonacci. Size is the board's single-select; map it from the points.

| Points | Size | Looks like | Anchors (merged) |
| --- | --- | --- | --- |
| 1 | XS | One file or two, a guard, an include, a flag. No new behavior. | PR #71 (3 files, +8) - render_engine include under debug; PR #44 (4 files, +52/-11) - screen artifacts fix |
| 2 | S | One component, no new structs, tests already cover the shape. | #37 (7 files, +232/-15) - skip bindings on inactive screens; PR #45 (8 files, +121/-20) - accept a serial-port argument |
| 3 | M | One component plus its tests, or a self-contained addition with a new config surface. | #66 (11 files, +247/-4) - CI workflows; #38 (17 files, +448/-261) - dirty bitmask migration |
| 5 | L | Two or more components move together, or one component changes shape and both platforms follow. | #69 (13 files, +897/-384) - shared dispatch in `dash_app`; #67 (29 files, +787/-745) - CMake presets and pinned deps |
| 8 | XL | A new subsystem, a protocol change, or a refactor that touches the tree. Needs its own review pass. | #68 (56 files, +840/-162) - portable libs out of `fw/components`; #46 (24 files, +1894/-95) - `TELEM_PKT_SYSTEM`; #34 (24 files, +1392/-656) - normalized telemetry fields; #48 (20 files, +1059/-43) - skin teardown fix |
| 13 | XL | Does not fit one branch. | #56 (exporter GUI) took four PRs and ~4 700 lines - it should have been split, and a 13 is the signal to propose splitting rather than the estimate to file |

If the board's Size field offers different options than XS/S/M/L/XL, run
`python .claude/skills/issue-writer/scripts/project_board.py fields` and map the points onto
whatever it has, in order, smallest to largest.

## What moves an estimate up

These are the things that have historically cost more than the diff suggested in this repo, so
weigh them before settling on a number:

- **Both build systems.** Anything under `libs/` has to configure and pass under the root CMake
  *and* under ESP-IDF, and the test stubs (`render_engine_add_library()` and friends) usually need
  a new configuration too.
- **The protocol.** A packet or struct change is never one edit: `libs/protocol`, the consumer,
  the exporter and its tests move together, and the exporter is a separate application that must
  stay in sync.
- **Firmware-only surfaces.** Anything that can only be verified on hardware (backlight, panel
  restart, SD card, PSRAM) costs more than its line count, because the host tests cannot close it.
- **A defect with no reproduction.** If step one is "measure it", the ticket carries investigation
  risk that a feature of the same size does not. Estimate the investigation, and say in the issue
  that the number will move once the measurement lands.

## What does not move it

Line count alone. #68 touched 56 files for +840 lines because most of it was moves; #46 touched 24
files for +1894 because it was new code with new tests. Both are 8s. Count the *decisions* an
implementer has to make and the surfaces they have to keep in sync, not the diff.

## Saying it in the draft

One line, in the part you show the user before creating anything:

> **Board:** Ready for pick up - 5 points, size L. Two components move together (`telemetry` gains
> the watchdog, `dash_app` drives it) and both render loops follow, which is where #69 landed.

Naming the anchor is what makes the number arguable instead of arbitrary, and the user overruling
it is a normal outcome - take their number and move on.
