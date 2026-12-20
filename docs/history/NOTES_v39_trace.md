# v39-trace (from v38) - layout tracer, NO behaviour change
Dialog text is mis-centred: main-menu EXIT dialog ~192px too far right (clipped), in-race PAUSE/QUIT dialogs ~192px too far left.
Findings (MANXTT.EXE): text lines are centred as  x = box.x0 + ((box.x1 - box.x0) - linewidth) / 2  (code 0x4575e4..0x457612);
box rect = [0]=x0 [4]=y0 [8]=x1 [0xc]=y1; rects are set by SetRect at 0x455720 (eax=rect, edx=x0, ebx=y0, ecx=x1, stack=y1).
Screen-size words live at 0x48e960 (W) / 0x48e964 (H) and 0x48e98c / 0x48e990; most menu SetRects are hardcoded 0,0,640,480.
Hypothesis: menu dialog box uses W=1024 (centre 512 in the left-640 area -> +192 on screen), race dialog uses 640 (centre 320).
Tracer: create mxt_trace_on in the game folder BEFORE starting; each distinct call of SetRect (0x455720), LineAdd (0x456cd0) and
LineDraw (0x4577f0) is logged once as [trace] lines (max 2500). Without the file there is zero overhead.
Next: read the [trace] lines for the two dialogs, find the SetRect/caller that builds the dialog text box, patch its x0/x1 (byte-checked, like host.c's patch table).

## v40
Adds the 2D draw tracer (every distinct call of the sprite draw method at vtable+0x8c: site, x, y, sprite, scale) printed at the top of each PROF window as [draw] lines. Use: open a dialog, press PROF, wait 15 s, LOG.
