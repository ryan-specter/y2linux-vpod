/* The accessories the vPod layer presents to the guest firmware.
 *
 * The iPod Video records through an accessory: its codec has an ADC and the
 * I2S unit has a capture direction, but there is no microphone in the player
 * itself, so the software only opens the recorder when it believes a
 * voice-recorder or line-in accessory is attached. The Y2 does have a
 * microphone, and an FM tuner can be built from the platform's radio, so this
 * module presents either one as that accessory: the guest's own accessory
 * detection sees a contact closed, and the samples its capture path reads
 * come from the host instead of silence.
 *
 * Two state files, written by the Quick Menu and read here, choose what is
 * presented. Neither exists by default, and absent means off, so a guest that
 * never opens the menu sees exactly the machine it saw before:
 *
 *   /data/podium/accessory/mic   "on" or "off"
 *   /data/podium/accessory/fm    line 1 "on" or "off", line 2 a frequency
 *                                in kHz (optional)
 *
 * PODIUM_ACCESSORY_DIR moves the two files (tests use this).
 *
 * The audio itself comes from one source at a time, because the guest has one
 * capture input: the microphone while only the microphone is on, the tuner
 * while the tuner is on. A source is, in order of preference:
 *
 *   PODIUM_MIC_CAPTURE / PODIUM_FM_CAPTURE = "alsa:NAME"
 *       capture from that ALSA PCM through arecord, one child process
 *   PODIUM_MIC_CAPTURE / PODIUM_FM_CAPTURE = PATH
 *       read raw PCM from that file or FIFO
 *   <accessory dir>/mic-device or fm-device
 *       that accessory's "alsa:NAME" or PATH, written by the radio menu when
 *       no env value is set (mic.pcm/fm.pcm remains the last fallback)
 *   <accessory dir>/mic.pcm or fm.pcm
 *       read raw PCM from that file when it exists
 *
 * Raw PCM is signed 16 bit little endian stereo at 44100 Hz, the rate the
 * guest's I2S unit runs at (dev_i2s.c), so no resampling is needed. A source
 * that cannot keep up is handled by repeating the last frame, and one that
 * runs ahead is left in the kernel's buffer: the guest thread never waits for
 * either.
 */
#ifndef ACC_H
#define ACC_H

#include <stdint.h>

/* Which accessory a source belongs to. The values index the cached state. */
enum acc_kind { ACC_MIC = 0, ACC_FM = 1, ACC_KIND_COUNT = 2 };

/* The PMU's accessory-detect channel reading when such an accessory is
 * presented. The channel is the PMU's ADCIN1 through the resistive divider
 * (dev_i2c.c); an open connector reads the full scale, which is how every
 * guest concluded "no accessory" until now. A plugged accessory closes the
 * detect contact to ground through its identification resistor, so the
 * channel reads near the bottom of the scale. The exact counts for this board
 * are not documented, so this is a modelling choice that only has to differ
 * from "open" and can be overridden with PODIUM_ACC_DETECT (0-1023) while
 * measuring a guest's own detection. */
#define ACC_DETECT_COUNTS 0x100

/* Re-read the two state files when the cached copy is older than the poll
 * interval (500 ms of host time). Cheap: one comparison when the cache is
 * fresh. Side effects: may open or close the audio source. */
void acc_refresh(void);

/* Read the state files now, whatever the cache says. For tests and for a
 * caller that has just seen the menu write them. */
void acc_refresh_now(void);

/* Forget the cached state and close the source: a guest reset, a snapshot
 * load or a replay must start from what the files say now, with no samples
 * left over from the previous run. */
void acc_reset(void);

/* 1 when an accessory is presented (the microphone or the tuner is on), 0
 * otherwise. This is what the accessory-detect channel reports. */
int acc_present(void);

/* The PMU ADC reading of the accessory-detect channel: ACC_DETECT_COUNTS
 * while an accessory is presented, the full scale (1023) when none is. */
uint16_t acc_detect_counts(void);

/* 1 while the guest's capture input carries samples: an accessory is on and
 * has a source (or is waiting for one, in which case it carries silence). */
int acc_capture_active(void);

/* The next frame of the capture input, signed 16 bit, left then right.
 * Returns 1 and fills frame[] while acc_capture_active(), 0 when no
 * accessory is presented. Never blocks: an empty buffer repeats the last
 * frame, so the guest's own timing (and its recording clock) is undisturbed
 * by a slow or absent source. */
int acc_capture_frame(int16_t frame[2]);

/* The tuner's frequency in kHz from the state file's second line, or 0 when
 * it is absent or out of the FM band. */
unsigned acc_fm_khz(void);

/* Close a tuner capture source when the 3.5 mm plug leaves or the tuner has
 * stayed off for a second, even if the guest has stopped reading the capture
 * input (paused Radio screen, so acc_refresh is no longer called). After a
 * power-off close the source reopens only once the tuner is on again. */
void acc_jack_guard(void);

/* "mic", "fm" or "" for a status log: which source the capture input is
 * reading. */
const char *acc_source_name(void);

#endif /* ACC_H */
