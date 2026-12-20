# v46 (on top of v45)
* From the v45 log (no PROF): `[trace] Draw site=004396f8 x=256 y=192 sc=2.10` x4 (ids ..6c68/6c4c/6c30/6c14) = countdown 3-2-1-GO, fn 0x4396b0 (`mov ebx,0x100` at 0x4396dd) -> patch imm 0x4396de -> 0x1c0.
* `site=004397a2 x=240 y=216` + `004397d5 x=272 y=216` (before racing=1) = "3 LAPS RACE" line, fn 0x439710: sprites at x=224 (only when n>10), 240, 272, y=216 -> all three +192 (0x439744, 0x439777, 0x4397bf).
* Group names: `countdown centre`, `3 laps race centre` (off with mxt_msg_off).
* NOT yet found: "YOUR RANK IS" label and the extension time text: the log ended before the finish/checkpoint, so no `[trace] Draw` line for them. Needs a LOG taken after them.
