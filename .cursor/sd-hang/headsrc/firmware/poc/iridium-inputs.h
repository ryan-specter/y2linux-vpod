/*
 * iridium-inputs.h: which evdev nodes are this player's own controls.
 *
 * The front ends open every evdev node so a board revision with a different
 * numbering still works. Not every node belongs to the handheld, though: a
 * Bluetooth audio device publishes an AVRCP node carrying that device's media
 * keys (Back, Play, Power, volume). Those are the speaker's or headset's
 * buttons, not the iPod's. A speaker that connected its audio while a guest
 * ran sent a Back, the front end read it as the Menu hold that leaves a guest,
 * and the vPod dropped to the selector mid-song; the same node's Power could
 * flick the hold switch and leave the wheel inert.
 *
 * iridium_input_is_own(fd, name) answers 1 only for a node of this device. It
 * refuses the Bluetooth bus, which BlueZ uses for AVRCP, and a name ending in
 * "(AVRCP)", which is what BlueZ calls the node - so a stack that reports it on
 * a virtual bus is covered as well. Everything else is accepted: the Y2's
 * navigation keys, click-wheel, PMIC keys, audio jack switch, the uinput test
 * keypad, and a board revision whose keys arrive over USB or HID.
 *
 * Header-only (a static function per front end) like iridium-click.h, so the
 * static screens and the dynamic front ends can share it without a library.
 * Read-only: it inspects the node and never writes to it.
 */
#ifndef IRIDIUM_INPUTS_H
#define IRIDIUM_INPUTS_H

#include <linux/input.h>
#include <string.h>
#include <sys/ioctl.h>

/* Return 1 when the evdev node fd (named name) is one of this player's own
 * controls. Inputs: an open evdev descriptor and its EVIOCGNAME string (either
 * may be empty). No side effects. */
static int iridium_input_is_own(int fd, const char *name)
{
    struct input_id id;

    if (name && strstr(name, "(AVRCP)"))
        return 0;
    if (ioctl(fd, EVIOCGID, &id) == 0 && id.bustype == BUS_BLUETOOTH)
        return 0;
    return 1;
}

#endif
