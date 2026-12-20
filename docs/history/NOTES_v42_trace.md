# v42-trace (from v41) - display-list tracepoints, NO behaviour change
v41 log (main-menu EXIT dialog) findings:
* WinOrigin X/Y = 0 in the menu (g958=1, W=W2=1024): the game does NOT apply an origin of -192 to the menu. Earlier theory (origin applied twice) is NOT supported.
* The "Sprite" lines of v41 are font GLYPH descriptors (uv in the font atlas, size in 16.16), not screen positions -> relabelled "Glyph" in v42.
* Screen x of every sprite is computed in the display-list renderer (function 0x457d80): xoff = [list+0x48] + [list+0x38] (0x457e37), then for each sprite
  x = [inst+0x18] + xoff, y = [inst+0x1a] + yoff (0x4580a?-0x4580d6) before clip (0x467cb0) and draw (0x46b4b0).
v42 adds (with mxt_trace_on): `[trace] ListOrigin` (0x457e37: xoff and the list's rect/offset fields) and `[trace] SpriteAt` (0x4580d6: sprite x,y and offsets, armed ~240 frames after a text line is added).
Plan: compare ListOrigin xoff / SpriteAt x of the dialog text lines vs the EXIT button/box to find the +192 (menu) / -192 (race pause + quit) source.
