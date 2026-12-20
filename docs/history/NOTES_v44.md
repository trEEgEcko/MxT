# v44 - end-of-race message centring (on top of v43)
Group `race messages centre` (switch: file mxt_msg_off in the game folder), 7 byte-checked sites:
* sprite draws at x=320,y=240 (mov ebx,0x140): imm at 0x436fe8 0x4370ab 0x437117 0x4376ca 0x4377ee -> 0x200 (512)   [end-of-race / timer messages]
* two calls to 0x45bd10 pushing float 320.0 (0x43a00000, other args 280.0 and 2.0): imm at 0x437070 and 0x437786 -> 512.0 (0x44000000)   [probably the rank / ordinal text]
NOT patched on purpose: 0x4393ef (x=320,y=64) and 0x43967f (x=320,y=32): single members of the TIME HUD rows (x=288..344 y=64; x=288,320 y=32), moving one would split the group.
Which site is which message (TIME IS UP / 3 LAPS RACE / TIME EXTENSION / YOUR RANK IS / countdown) is NOT confirmed - messages are images. The countdown "3-2-1-GO" is not among these
(its draw heights differ); if it is still off after v44, trace it with LOG while it is on screen ([draw] lines with x near 320 need PROF running; or arm mxt_trace_on).
