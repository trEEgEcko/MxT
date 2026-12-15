# v47 (on top of v46)
* User screenshots (v46): countdown + TIME EXTENSION box OK; extension time counter, FINAL LAP box, finish screen CONGRATULATIONS / YOUR RANK IS still in 640-space.
* Extension time text: fn 0x438230 (ebx=x/8, ecx=y/8). Callers in the state-2 handler: 0x435411 (ecx=0x1d, ebx=0x24) and 0x4354bf (ecx=0x19, ebx=0x24; the y=200 one seen in the log at x=288..336). Patch imm 0x435417 / 0x4354c5: 0x24 -> 0x3c (x 288 -> 480).
* FINAL LAP box: fn 0x4386e8 (called via 0x432730 from 0x435445): sprite at (240,280), imm 0x43871e -> 0x1b0.
* Finish screen: sprites at (80,96) [CONGRATULATIONS, 0x437718, id +0x1e4] and (80,176) [YOUR RANK IS, id +0x200, two paths 0x43774b and 0x437043] -> imm 0x437702/0x437735/0x43702d 0x50 -> 0x110. Rank number floats were already patched in v44.
* Groups: `finish screen centre`, `final lap box centre`, `extension time centre` (off with mxt_msg_off).
* Not verified on device: final lap box and finish screen (positions derived from code + screenshot geometry).
