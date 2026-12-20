# v45 (on top of v44)
* v44 phone result (user screenshots): PAUSED/CONTINUE/RESTART/EXIT centred; "8th" (float 320.0 -> 512.0) centred. Still at x~320: TIME EXTENSION box (+ its time "0:32:34"),
  the "YOUR RANK IS" label, "3 LAPS RACE", the countdown digits.
* Screen scale facts (race): the 1024x480 picture fills the whole 2400px-wide screen horizontally (x = screen/2.344) and 2.25 vertically (y = screen/2.25).
* TIME EXTENSION box = tiny function 0x438750 drawing one sprite at (200,144) with `mov ebx,0xc8` at 0x43877d (matches the screenshot: box x 200..439, y 144). Patched +192 (group `time extension box`, off with mxt_msg_off).
  Its sibling function 0x4386e8 draws a sprite at (240,280) (`mov ebx,0xf0` at 0x43871d): unknown message, NOT patched.
* New tracer (needs mxt_trace_on, no PROF): `[trace] Draw site=.. x= y= id= sc=` for each NEW draw call with x 160..480 and y 100..310 (the centre region), so the code site of the
  countdown / YOUR RANK IS / 3 LAPS RACE / the extension timer can be read from one LOG taken while those are on screen.
