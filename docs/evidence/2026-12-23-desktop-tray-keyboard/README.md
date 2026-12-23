# Desktop keyboard tray, native 480x360 (host render)

`iridium-pointer.c` now draws its keyboard dock itself at 480x360 in the OSOS
Search tray style (glossy black bar, white field, dark strip, blue chosen
key) with the four Iridium character sets plus a keys set. The dock slides up
from the bottom edge in 8 frames.

The PNGs here are host renders of the marked `OSK_RENDER_BEGIN` block in
`firmware/poc/iridium-pointer.c` (the same block the ARM binary uses), not
captures from the player or the X server:

| File | Set | Chosen key | Text |
|---|---|---|---|
| `abc0.png` | abc | a | hello |
| `abc_enter.png` | abc | Enter glyph | hello |
| `num_mid.png` | 123 | Delete | www.example.com/long/path |
| `keys5.png` | keys | Right | hello |

Checks: `arm-linux-gnueabihf-gcc -std=gnu99 -Wall -Wextra -O2` compiled
`iridium-pointer.c` with no warnings; host clang built the render harness.

Not verified: on the Y2, the X server, the slide animation in real time, or
the pointer program's input path.
