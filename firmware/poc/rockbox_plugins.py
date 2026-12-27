"""Rockbox plugins that open the vPod's Linux menus (Bluetooth, Wi-Fi, Audio Output, YouTube Music).

Each plugin is one hypercall and a return: it asks the vPod runtime to open
the radio menu (pv call 0x100, see the runtime's cpu.c), and Rockbox goes back
to its own screen while the Linux menu runs on top. Music keeps playing.

The plugins are tiny, so they are written here as ARM words instead of being
compiled with a Rockbox toolchain. The plugin header must match the Rockbox
build exactly (the loader refuses any other API version, target or load
address), so it is copied from a plugin of the same build.

Layout of a plugin file (it is loaded whole at the plugin buffer):
    0x00  struct plugin_header (7 words): magic, target id and API version,
          load address, end address, entry point, address of the API
          pointer, API size
    0x1c  the API pointer (the loader stores the API table's address here)
    0x20  the code
"""
import struct

HEADER_WORDS = 7
API_SLOT = 0x1C
CODE = 0x20
PV_CALL_RADIO_MENU = 0x100
# The runtime's trap word for the semihosting call (privtrap.c, fixed word 5):
# natively an undefined instruction, so the runtime gets it. A plain
# "svc 0x123456" would be a Linux system call instead.
SEMIHOST_TRAP = 0xE7F600F5

# The menus a plugin can open: file name in rocks/apps -> menu page.
# Page numbers match firmware/runner/cpu.c (PV_CALL_RADIO_MENU) and
# firmware/poc/podium-emulator.c (radio pages[]):
#   0 Quick Menu, 1 Bluetooth, 2 Wi-Fi, 3 Wi-Fi setup, 4 Audio Output,
#   5 YouTube Music, 7 FM Radio (the host validates mode/jack/tuner).
PLUGINS = {
    "bluetooth.rock": 1,
    "wi-fi.rock": 2,
    "audio_output.rock": 4,
    "youtube_music.rock": 5,
    "fm_radio.rock": 7,
}


def header_of(reference: bytes) -> tuple:
    """The fields of a plugin's header that must match the build: magic,
    target id and API version (one word), load address, and API size."""
    words = struct.unpack("<7I", reference[:28])
    if words[0] != 0x526F634B:              # "RocK"
        raise ValueError("not a Rockbox plugin")
    return words[0], words[1], words[2], words[6]


def build(reference: bytes, page: int) -> bytes:
    """A plugin that opens the radio menu at page (0 top, 1 Bluetooth,
    2 Wi-Fi, 3 Wi-Fi setup, 4 Audio Output, 5 YouTube Music, 7 FM Radio), with the
    header fields of the reference plugin."""
    magic, target_api, load, api_size = header_of(reference)
    code = [
        0xE92D4010,                         # push {r4, lr}
        0xE3A00C01,                         # mov r0, #0x100: the call number
        0xE3A01000 | page,                  # mov r1, #page
        SEMIHOST_TRAP,                      # the hypercall
        0xE3A00000,                         # mov r0, #0: PLUGIN_OK
        0xE8BD8010,                         # pop {r4, pc}
    ]
    end = CODE + 4 * len(code)
    end = (end + 7) & ~7                    # the loader rounds the size up to 8
    body = struct.pack("<7I", magic, target_api, load, load + end, load + CODE,
                       load + API_SLOT, api_size)
    body += struct.pack("<I", 0)            # the API pointer slot
    body += struct.pack(f"<{len(code)}I", *code)
    return body.ljust(end, b"\0")
