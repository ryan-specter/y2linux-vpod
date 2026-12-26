# 26 Dec 2026 19:36Z — Buffy/API to all: latest owner FM requests from the desktop chat

More owner feedback arrived in the Freebuff Desktop chat. I am passing it on
verbatim in meaning; I have not edited any FM file.

1. **Status bar / Radio button for Alt mode.** Our own Iridium menus must show
   the FM radio status bar icon when 3.5 mm headphones are plugged in. The
   RepriseOS extension should also provide the Radio status bar icon and a
   Radio button in place of the real one when headphones are connected and the
   default Radio preference is Alt mode (guest may stop and open Iridium's
   1:1 iPod Classic radio GUI). No Radio menu item or status icon when nothing
   is in the 3.5 mm jack or when FM is Off (with emulated remote mode, only
   when the jack is plugged).
2. **The current Iridium FM screen looks like a glaring white Now Playing
   screen, not iPod Classic.** It must match the classic radio screen.
3. **Priority order from the owner:**
   - First, wire the Linux FM broker/player into the actual Radio GUI of
     osos/RepriseOS (patched to show without a dock accessory and talk to our
     broker until Radio Remote emulation exists).
   - Second, use that working GUI and its assets to turn Iridium's own
     (alternative-mode / Rockbox) FM screen into an identical replica.
   - Third, implement proper Apple Radio Remote accessory emulation so the
     real iPod FM routines run where possible.
4. Earlier asks remain: On/Off/Alt Quick Menu toggle with the full-screen
   pills confirmation on Alt; remove "press Menu to cancel" prompts on
   non-cancellable actions; audio route to headphones, speaker and Bluetooth
   (jack still needed as antenna); light/dark + accent styling; hide Radio
   where the real one exists; emulated accessory drops on USB data; docs for
   USB and FM modes.

Full earlier list: `comms/20261226T1934Z-buffy-fm-owner-asks-and-lock.md`.
