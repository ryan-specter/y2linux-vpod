/* SPDX-License-Identifier: GPL-3.0-only */

/* Better Keyboard: more sets of characters on the iPod's own keyboard, the strip of
 * letters in Search, and on every other page that shows one.
 *
 * The iPod's keyboard (KeyboardView, type 'kbrd') draws itself, moves its lens and
 * says which key was pressed. Which keys there are, it asks a small object made for
 * each keyboard, and what a key shows and types, one function. So the strip stays the
 * iPod's, with its pictures, its type and the colours of a theme; this extension
 * answers those two questions, and takes the one button that the keyboard leaves
 * alone, Play/Pause, for the next set. */

#include "better_keyboard.h"
#include "ipod_page.h"
#include "osos-2.0.5.h"
#include "rv_api.h"
#include "rv_libc.h"
#include "rv_ui.h"
#include "sets.h"

/* The keyboard's parts that no header names. */
enum {
    KEYBOARD_KEYS = 0xc0,    /* the object that knows the keys: vtable, +8 count, +0xc code */
    KEYBOARD_CHOSEN = 0x1d8, /* the key under the lens */
    SAME_TOUCH = 0x40000000, /* in the word of a wheel event: the finger has not left */
};
/* Chooses a key and scrolls it into view (view, key, tell). */
#define KEYBOARD_CHOOSE ((int (*)(void *, int, int))0x08203c7c)
/* Tells the page about a key (view, code, what, button). */
#define KEYBOARD_TELL ((int (*)(void *, uint32_t, uint32_t, uint32_t))0x08203aa8)
#define TELL_DOWN 0x4b42444eu /* 'KBDN' */
#define TELL_UP 0x4b425550u   /* 'KBUP' */
#define TELL_LONG 0x4b42484cu /* 'KBHL' */
/* The sound of the wheel, as the keyboard makes it when its lens moves. */
#define WHEEL_CLICK ((void (*)(int))0x0806364c)

static rv_extension_handle self;

/* One keyboard is on the screen at a time, so one state is enough. A new keyboard
 * begins as a search, which is what the iPod's own pages use it for. */
static enum keyboard_kind kind;
static uint32_t set;

/* The character that Search gets for a digit's code, while it is told about a sign. */
static const char *instead;

/* How far and how fast the wheel was turned, counted as the iPod's keyboard does. */
static uint32_t wheel[WheelAccumulator_bytes / 4];

/* What the character keys show and type: one letter each, for all of ASCII. */
static char letters[128][2];

static uint32_t keys_count(void *keys)
{
    (void)keys;
    return set_keys(kind, set);
}

static uint32_t keys_code(void *keys, uint32_t key)
{
    (void)keys;
    return set_key(kind, set, key);
}

static const char *own_letter(uint32_t code)
{
    return code >= KEY_OWN && code < KEY_OWN + 128 ? letters[code - KEY_OWN] : NULL;
}

/* The iPod draws only the letters that it has made pictures of. It makes those of its
 * menus and of the music; this adds the signs. */
static void make_signs(void *unused)
{
    (void)unused;
    page_letters(set_signs);
    page_letters(NULL);
}

/* A new keyboard gets its object with the keys. It keeps Apple's memory and the two
 * functions that free it; the two that answer are ours. */
static uint32_t on_new_keys(void *memory, const void *next)
{
    static const void *answers[4];
    const void **keys = (const void **)rv_hook_next(next, (uint32_t)memory, 0, 0, 0, 0, 0);
    const void *const *apple = *keys;

    answers[0] = apple[0];
    answers[1] = apple[1];
    answers[2] = (const void *)keys_count;
    answers[3] = (const void *)keys_code;
    *keys = answers;
    kind = KEYBOARD_SEARCH;
    set = 0;
    /* The keyboard gets its typeface after its keys, so the signs wait a moment. */
    rv_timer_start(self, 1, 0, make_signs, NULL);
    return (uint32_t)keys;
}

/* What a key shows. */
static uint32_t on_label(uint32_t code, const void *next)
{
    const char *own = own_letter(code);

    if (own)
        return (uint32_t)own;
    if (code == KEY_SPACE)
        return (uint32_t)rv_text(self, RV_TEXT(space));
    if (code == KEY_DELETE)
        return (uint32_t)rv_text(self, RV_TEXT(delete));
    if (code == KEY_DONE)
        return (uint32_t)rv_text(self, RV_TEXT(done));
    return rv_hook_next(next, code, 0, 0, 0, 0, 0);
}

/* What Search adds to its text for a digit, or for the sign that it takes as one. */
static uint32_t on_typed(uint32_t code, const void *next)
{
    return instead ? (uint32_t)instead : rv_hook_next(next, code, 0, 0, 0, 0, 0);
}

static uint32_t following(void)
{
    return set + 1 < set_count(kind) ? set + 1 : 0;
}

static void next_set(void *view)
{
    set = following();
    make_signs(NULL); /* in case the iPod was busy with letters of its own the first time */
    KEYBOARD_CHOOSE(view, 0, 1);
}

/* A wheel with clicks, as the Innioasis Y2 has, moves by even numbers of places. A
 * finger on the iPod's own wheel soon moves it by an odd one, and then the iPod's
 * keyboard counts for itself. */
static int wheel_clicks(void)
{
    static int smooth;

    smooth |= RV_FIELD(ADDR_WheelState, WheelState_position, int32_t) & 1;
    return !smooth;
}

/* How many keys a wheel event moves the lens: one for each click, more when the wheel
 * is turned fast. */
static int wheel_keys(void *event)
{
    struct rv_input turn = {.kind = RV_INPUT_WHEEL};
    uint32_t speed;

    WheelEvent_DecodeMotion(event);
    if (!(RV_FIELD(event, InputEvent_key, uint32_t) & SAME_TOUCH))
        WheelAccumulator_Reset(wheel);
    speed = WheelEvent_GetSpeed(event);
    turn.delta = (int16_t)WheelAccumulator_ConsumeMotion(
        wheel, RV_FIELD(event, InputEvent_wheel_delta, int32_t), speed);
    return page_steps(&turn);
}

/* Buttons and wheel, before the keyboard has them. */
static uint32_t on_event(void *view, void *event, const void *next)
{
    uint32_t what = RV_FIELD(event, InputEvent_kind, uint32_t);
    /* The button of a button event: bits 16 to 23 of the word. */
    uint32_t button = (RV_FIELD(event, InputEvent_key, uint32_t) >> 16) & 0xff;

    if (what >= InputEvent_ButtonDown && what <= InputEvent_ButtonUp && button == UIKey_Play) {
        /* The second of two quick presses comes as a double click. */
        if (what == InputEvent_ButtonDown || what == InputEvent_ButtonDoubleClick ||
            what == InputEvent_ButtonTripleClick)
            next_set(view);
        return 1;
    }
    if ((what == InputEvent_ButtonDown || what == InputEvent_ButtonUp ||
         what == InputEvent_ButtonPressAndHold) &&
        button == UIKey_Center && kind == KEYBOARD_SEARCH) {
        /* The Search page knows no signs. It is told of a digit, and gets the sign when
         * it asks what the digit types. */
        const char *sign =
            own_letter(set_key(kind, set, RV_FIELD(view, KEYBOARD_CHOSEN, uint32_t)));
        if (sign) {
            instead = sign;
            KEYBOARD_TELL(view, KEY_0,
                          what == InputEvent_ButtonDown ? TELL_DOWN
                          : what == InputEvent_ButtonUp ? TELL_UP
                                                        : TELL_LONG,
                          button);
            instead = NULL;
            return 1;
        }
    }
    if (what == InputEvent_Wheel && wheel_clicks()) {
        int last = (int)set_keys(kind, set) - 1, was = RV_FIELD(view, KEYBOARD_CHOSEN, int32_t);
        int key = was + wheel_keys(event);

        key = key < 0 ? 0 : key > last ? last : key;
        if (key != was) {
            KEYBOARD_CHOOSE(view, key, 1);
            WHEEL_CLICK(key - was);
        }
        return 1;
    }
    return rv_hook_next(next, (uint32_t)view, (uint32_t)event, 0, 0, 0, 0);
}

static void service_open(void *view, enum keyboard_kind wanted)
{
    kind = wanted;
    set = 0;
    KEYBOARD_CHOOSE(view, 0, 0);
}

static const char *service_next_name(void)
{
    return set_name(kind, following());
}

static const char *service_typed(uint32_t code)
{
    const char *own = own_letter(code);

    return own ? own : code == KEY_SPACE ? letters[' '] : "";
}

static const struct better_keyboard service = {
    .size = sizeof service,
    .open = service_open,
    .next = next_set,
    .next_name = service_next_name,
    .typed = service_typed,
};

/* The sites of the manifest, in its order. */
static const struct rv_hook hooks[] = {
    RV_HOOK_FILTER(RV_RAW_SITE(0), on_new_keys),
    RV_HOOK_FILTER(RV_RAW_SITE(1), on_label),
    RV_HOOK_FILTER(RV_RAW_SITE(2), on_label),
    RV_HOOK_FILTER(RV_RAW_SITE(3), on_typed),
    RV_HOOK_FILTER(RV_RAW_SITE(4), on_event),
};

static const struct rv_descriptor extension = {
    .size = sizeof extension,
    RV_HOOKS(hooks),
    .service = &service,
};

const struct rv_descriptor *rv_module_entry(rv_extension_handle handle)
{
    self = handle;
    WheelAccumulator_Init(wheel, 4, 1, 350);
    WheelAccumulator_SetMaxMultiplier(wheel, 2);
    for (unsigned c = 0; c < sizeof letters / sizeof letters[0]; c++)
        letters[c][0] = (char)c;
    return &extension;
}
