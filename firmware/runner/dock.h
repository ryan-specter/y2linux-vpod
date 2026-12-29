/* The FM radio remote accessory of the vPod's dock connector.
 *
 * The iPod Video's 30-pin connector carries a serial port (the firmware's
 * SER0 at 0x70006000) that accessories speak the accessory protocol on.
 * The iPod radio remote is such an accessory: when it declares the RF Tuner
 * lingo (0x07) during identification, the firmware makes a Radio menu
 * item available, and its tuner screen then controls the accessory's RF
 * band, tuner frequency and mode. The Y2's FM tuner (the platform's
 * connectivity block) is behind it.
 *
 * This module is that accessory: dev_soc.c hands it the guest's bytes and
 * the guest reads the packets it builds. It is attached when the FM state
 * is on (the Wireless menu's FM radio row) or when the platform's 3.5mm
 * jack has a plug, because a real remote's headphones are its antenna.
 *
 * The platform contract is two files beside the microphone/FM state
 * (see acc.h), in the accessory directory (PODIUM_ACCESSORY_DIR):
 *
 *   fm    line 1 "on" or "off": the Wireless menu's FM radio switch
 *         (the accessory is attached and acc.c's capture carries its
 *         sound); line 2 the frequency in kHz. The accessory never
 *         writes line 1: a real remote stays attached when a firmware
 *         powers its tuner down.
 *   rds   optional, written by the platform's radio daemon:
 *           station <khz> <rssi>  a station the daemon found (0-255)
 *           rt <text>            RadioText of the tuned station
 *           psn <name>           its Program Service Name
 *           stereo 0|1           the source is stereo
 *           rssi <0-255>          the tuned channel's signal level
 *         A file that is missing, empty or half-written simply leaves the
 *         previous values.
 *
 * The port has no UART access here: the guest's serial model calls the
 * functions below, and an external accessory on /run/podium/uart-path or
 * PODIUM_UART takes the port instead when one is published (see
 * dev_soc.c).
 */
#ifndef DOCK_H
#define DOCK_H

#include <stdint.h>
#include <stdio.h>

/* 1 while the FM radio remote accessory is attached: the FM state is on,
 * or the platform's 3.5mm jack has a plug. */
int dock_presented(void);

/* The accessory's profile: the radio remote (default, the RF Tuner lingo,
 * docs/FM-RADIO.md) or a car's head unit / docking station (the advanced
 * remote lingo and the General lingo handshake a head unit runs,
 * docs/CAR-STEREOS.md). PODIUM_ACCESSORY=car or "car" on the first line
 * of the accessory directory's "profile" file selects the car; the profile
 * is read when the accessory appears. */
int dock_is_car(void);

/* What the device answered a car's questions with: its name and its model
 * number (empty until the answers arrive). For the log and the tests. */
const char *dock_device_name(void);
const char *dock_device_model(void);

/* 1 while the platform's 3.5mm jack has a plug (the remote's antenna).
 * PODIUM_DOCK_JACK=0/1 simulates it for a test without the player. */
int dock_jack(void);

/* Power the tuner off when the 3.5 mm plug leaves, even if no Radio Remote
 * link was presented (a USB host owns the port, or the guest screen is not
 * playing). Called from the machine tick. */
void dock_jack_guard(void);

/* One byte the guest's SER0 wrote (the accessory's receive input). Bytes
 * that do not form a valid packet are dropped, never answered. */
void dock_guest_byte(uint8_t c);

/* 1 and *c when the accessory sent a byte for the guest's RX queue. */
int dock_guest_read(uint8_t *c);

/* 1 while the accessory has a byte waiting for the guest (the LSR's
 * data-ready bit and the UART's receive interrupt). */
int dock_guest_available(void);

/* Bytes queued for the guest and not yet taken by the UART pump. */
unsigned dock_guest_pending(void);

/* The guest configured its serial port (a line-control write): a real
 * accessory answers a firmware that configured the port after it was
 * attached, so the identification restarts when it is complete. */
void dock_guest_configured(void);

/* Re-read the FM state and the jack, run the identification's timed
 * steps, and send the RDS and status notifications that are due. */
void dock_poll(void);

void dock_reset(void);
int dock_snapshot(FILE *f, int save);
void dock_status(char *buf, int len);

#endif /* DOCK_H */
