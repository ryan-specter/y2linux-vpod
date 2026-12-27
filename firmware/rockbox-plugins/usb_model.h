/* SPDX-License-Identifier: GPL-2.0-or-later */

/* The USB cable prompt's state and choices, shared by the Rockbox plugin and
 * its host tests. Linux asks the guest the same Charge/Connect question it
 * asks at the selector when Alternative USB mode is preferred. */

#ifndef USB_MODEL_H
#define USB_MODEL_H

/* Buttons of the prompt, left to right. Rockbox says Connect where the
 * RepriseOS screen says Sync. */
enum usb_prompt_button {
    USB_PROMPT_CHARGE = 0,
    USB_PROMPT_CONNECT = 1,
};

/* What host operation 49 reports. */
struct usb_prompt_state {
    int ask;         /* a Charge/Connect prompt is waiting */
    int alternative; /* Alternative USB mode is the preferred mode */
    int answered;    /* the host already has an answer for this ask */
};

/* Parse the "ask", "pref" and "answer" lines of the state reply. Always
 * leaves a complete struct; 0 when the reply is absent or fails to parse. */
int usb_prompt_parse(const char *reply, struct usb_prompt_state *state);

/* True when the prompt belongs on screen now. */
int usb_prompt_wanted(const struct usb_prompt_state *state);

/* Highlight after a left/right turn; the ends stop it. */
int usb_prompt_move(int selected, int forward);

/* Word sent to host operation 50 for the highlighted button. */
const char *usb_prompt_answer(int selected);

#endif
