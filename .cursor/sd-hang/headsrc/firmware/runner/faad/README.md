# FAAD2 objects for the runner

These 30 ARM EABI5 hard-float objects contain the FAAD2 AAC decoder used by
`firmware/runner/s5l8702.c` for Classic DSP jobs. They are the prebuilt
`faad_objs` from `nugget-y1-main/video/` (Copyright (c) 2026 norocoral, MIT
build wrapper), vendored here so a clean checkout does not depend on an
ignored reference tree.

FAAD2 itself is Copyright (C) 2003-2005 M. Bakker and contributors and is
distributed under GPL-2.0; see `licenses/GPL-2.0.txt`. Source:
https://github.com/knik0/faad2. The runner is already distributed under
GPL-2.0 as a whole.

Only `NeAACDecOpen`, `NeAACDecInit2` and `NeAACDecDecode` are used. Each DSP
program re-initializes the decoder with `NeAACDecInit2`; that resets seek and
stream state. The decoder is configured for raw AAC-LC access units, not ADTS.
