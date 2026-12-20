# v62 - mockup layout, narrow settings card + analog sensitivity slider, fix for "start failed rc=-1"
## start failed rc=-1 (user screenshot, black screen with SET/ESC/ENTER)
Cause: nativeStart returns -1 when the native `started` flag is already set ("one game per process", fixed load addresses). That happens whenever the Activity is RE-CREATED while the process lives: a gamepad being connected (navigation/keyboard config change - this is why it showed up "with the controller"), dark-mode / font / density changes, or reopening after Back (the process and game thread were still alive). Fixes:
* AndroidManifest configChanges now also lists keyboard|navigation|uiMode|density|fontScale|layoutDirection|locale|colorMode -> no re-creation for those.
* tryStart: rc == -1 while the game thread is still running (nativeStopped()==null) = re-attach (started=true), no error. If the game really ended in this process the message says to swipe the app away.
* onDestroy with isFinishing(): nativeStop() (new JNI), wait up to ~0.9 s for the game thread to end, then Process.killProcess -> the next launch is always a clean process (also stops background CPU/audio after Back).
## UI from the user's mockup (mxtfiles_and_mockup_guide.zip)
Art copied to assets/ui as btn_{cam,up,down,enter,esc,menu}_{idle,pressed}.png. Placement measured from the 2400x1080 mockup (visible bounding boxes vs art alpha bboxes; units u = H/10):
* top-right stack, menus AND race: menu icon (opens the card, replaces SET) 0.95x0.94 at right 0.26/top 0.19; Esc 0.96x1.00 right 0.25/top 1.18; Enter 0.95x1.01 right 0.26/top 2.20 (old text ESC/ENTER buttons and the top-right view button removed).
* race, bottom-left: camera (view, C) 1.25x0.97 left 0.35/bottom 3.19; gear up 1.06x1.05 left 1.95/bottom 3.13; gear down 1.04x1.05 left 3.12/bottom 3.14. D-pad hex and pedals unchanged (already matched the mockup). mxtmenuicon.png / mxtesc.png not used.
## Settings card
* Narrow single column like the mockup: 10.7u x 9.3u max (was 19u x 6.9u). Tabs unchanged (Video / Controls / Music / Tools).
* New "Analog sensitivity" slider (Controls tab): drag or tap; 0..100 -> steering gain 0.5x..2.0x (default 33 = 1.0x), shown as "1.0x", saved on release (pref "sens"). Applies to the on-screen analog stick only (gain on stickX, clamped to +-1 before the key PWM).
Checked: javac typecheck vs stubs, native link (-Wl,--no-undefined), overlay of the new art on the mockup (aligned), PIL preview of the card. NOT tested on device.
