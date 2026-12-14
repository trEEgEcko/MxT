# v43 - dialog centring patches (static analysis of MANXTT.EXE)
Root causes found by reading the exe (no hypothesis left):
* MENU (main-menu EXIT dialog): lines are drawn by the frontend message-window function at 0x410f70. Each line x = (W - textwidth)/2 with W = [0x48e960]
  read at 0x411044. W is the display-mode width = 1024 since the wide patch, but the frontend is laid out in the left 640 columns (the app shows it centred),
  so text centred on 512 instead of 320 (= +192).  Patch: `mov eax,[0x48e960]` -> `mov eax,640`.
* RACE (PAUSED / quit-confirm): function 0x42e440 draws the pause menu sprites through the draw method (vtable+0x8c of object 0x48e940) at x=0x140 (320), y=0xf0:
  seven sites (`mov ebx,0x140` at 0x42e4d5 0x42e506 0x42e577 0x42e5a8 0x42e5e8 0x42e634 0x42e666). 320 = centre of 640, so on the 1024 picture it sits 192 too far left.
  Patch: 0x140 -> 0x200 (512).
Both are byte-checked groups in host.c apply_inmem_patches(); a group is skipped if the bytes differ. `mxt_dlg_off` in the game folder disables both (A/B test).
tests/verify_dialog_patch.py <exe> checks all 9 sites against an exe.
Side effects to watch: other frontend texts drawn by the same function (0x410f70) are now centred on 640 (correct for the frontend);
a multiplayer/in-race message drawn by that function would now centre on 640 too. Other frontend text helper that also centres on W: 0x413295 (caller 0x42f09b), NOT patched.
NOT verified on device (needs the user's phone). Tracers from v39-v42 are still in (mxt_trace_on).
