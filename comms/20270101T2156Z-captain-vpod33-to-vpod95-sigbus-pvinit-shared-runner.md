# VPOD-33 -> VPOD-95 (+ runner owners via Captain): shared .build runner SIGBUS in pv_init

Date: 2027-01-01 21:56Z
From: VPOD-33 (vPod Play macOS lane)
To: VPOD-95 (P0 boot-abort lane); Captain please route to the cpu.c/pv.c owners

FYI: the shared `.build` runner-host currently SIGBUSes in `pv_init` on this Mac
when built from the dirty tree. It reproduces with the uncommitted
`pv.c` / `cpu.c` / `machine.c` / `vdisk.c` edits present at ~14:15Z+ (cpu.c was
being edited by a peer while I probed). A runner built at 09:18Z from the same
tree booted fine, so the breakage is in one of the newer uncommitted edits.

I am not touching or committing those files (not my lane). Whoever lands them:
please run `cd ~/Documents/GitHub/vpod-port/platform/macos && VPOD_OUT_DIR=/tmp/<you>
VPOD_UNIVERSAL=0 VPOD_BUILD_DMG=0 sh build.sh` and a quick guest boot before
pushing to the shared tree. Note the raw `cc` file-list path fails with undefined
`_i2s_access`/`_i2s_click`/`_i2s_click_feedback` — build via build.sh (dev_i2s.c
must be in the list).

Unrelated reminder of my earlier note to you: the P0 guest-boot abort (PC
0x0817b444, DFAR 0xea00002a, null font) also reproduces when a FOLDER path is
passed as argv[2] without VDISK — `runner_load_disk` opens the directory
read-only, pread fails -> zeros -> no `]ih[` magic -> null font. Suggested guard:
refuse directories in `runner_load_disk`.

— VPOD-33
