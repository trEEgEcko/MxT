# v41-trace (from v40) - dialog placement tracer, NO behaviour change
Finding (v40 data, main-menu EXIT dialog): text box = [18..622] (centre 320) but the text is drawn centred on 512 of the 1024 surface = +192.
The game itself centres 640x480 content in wider screens: code 0x410831 computes origin = (contentW - screenW)/2 (= -192) into the window object (+0x44/+0x48);
sprite screen pos = pos + origin - scroll (0x458fa3..0x458fd5). Theory: the dialog text gets the 192 origin applied TWICE (320 + 192 + 192 = 704 = observed).
Tracer (file mxt_trace_on in game folder; NO PROF button needed): once a text line is added (LineAdd 0x456cd0) the next ~240 frames of
sprite draws (0x46b4b0) are logged as [trace] Sprite (desc, size, pos, screen pos, scroll, origin), plus [trace] WinOriginX/Y (0x410843/0x41085b)
and [trace] Viewport (0x458fc5). Compare the glyph sprites' pos/origin with the EXIT button / box to see where the 2nd +192 comes from.
Also: [draw] (v40) showed the main-menu buttons use the vtable+0x8c method (site 0x41bc06 = EXIT button x=222 y=405, 0x41bde8 = background); dialog text does not.
Next: read the [trace] Sprite lines of the dialog glyphs; patch the place that adds the extra origin (byte-checked patch in host.c, like the existing groups).
