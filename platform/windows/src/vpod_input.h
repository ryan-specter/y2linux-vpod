/* Portable host input and toolbar logic for the vPod Windows host.
 *
 * Trackpad Wheel Mode and the opt-in Mouse Lock drive a virtual click wheel
 * with the same mapping as the macOS host: 96 counts per turn (3.75 degrees
 * each) mapped onto the runner's 0..119 absolute touch positions. The pure
 * functions here are unit-tested by test-input.c on any host. */
#ifndef VPOD_INPUT_H
#define VPOD_INPUT_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    VPOD_ACT_NONE = 0,
    VPOD_ACT_TOUCH_POS,   /* value: wire position 0..119 -> "@xx" */
    VPOD_ACT_TOUCH_LIFT,  /* "&" */
    VPOD_ACT_SELECT,      /* "\n" then release byte 0 */
    VPOD_ACT_SECTOR       /* value 1..4: Menu / Next / Play / Prev press+release */
};

typedef struct {
    int kind;
    int value;
} VpodInputAction;

typedef struct {
    int    active;
    int    ring_active;
    int    moved;
    int    on_center;
    int    sector;
    int    raw96;
    double last_angle;
    double accum;
    double vx, vy;
    int    click_on_center;
    int    click_sector;
} VpodVirtualWheel;

typedef struct { int x, y, w, h; } VpodRect;

/* Click-vs-drag for the toolbar firmware-name handle: 3 px of movement turns
 * a press into a window drag; less than that stays a click. */
#define VPOD_DRAG_THRESHOLD 3
typedef struct {
    int active;
    int moved;
    int down_x, down_y;
} VpodPressDrag;

typedef struct {
    VpodRect toolbar, hold, sys, mute, vol_track, battery, settings, plus, close;
    int      plus_visible;
} VpodToolbar;

typedef struct {
    char kind[12];
    char id[48];
    char name[64];
    char version[24];
    char state[16];
    long long bytes;   /* catalog download size (progress denominator) */
} VpodGetMoreRow;

int  vpod_wheel_wire_pos(int raw96);
int  vpod_wheel_raw96_from_xy(double dx, double dy);
int  vpod_wheel_sector_from_xy(double dx, double dy);
void vpod_vwheel_reset(VpodVirtualWheel *w);
void vpod_trackpad_map(double nx, double ny, double aspect,
                       double *qx, double *qy, int *on_center, int *sector);
int  vpod_trackpad_contact_down(VpodVirtualWheel *w, double nx, double ny,
                                double aspect, VpodInputAction *out);
int  vpod_trackpad_contact_move(VpodVirtualWheel *w, double nx, double ny,
                                double aspect, VpodInputAction *out);
int  vpod_trackpad_contact_up(VpodVirtualWheel *w, VpodInputAction *out);
void vpod_vwheel_relative_begin(VpodVirtualWheel *w);
int  vpod_vwheel_relative_move(VpodVirtualWheel *w, double dx, double dy,
                               VpodInputAction *out);
void vpod_vwheel_press(VpodVirtualWheel *w);
int  vpod_vwheel_release(VpodVirtualWheel *w, VpodInputAction *out);

void vpod_press_down(VpodPressDrag *p, int x, int y);
int  vpod_press_move(VpodPressDrag *p, int x, int y);
int  vpod_press_up(VpodPressDrag *p);
void vpod_press_reset(VpodPressDrag *p);

void vpod_toolbar_layout(VpodToolbar *t, int win_w, int sys_text_w, int plus_supported);
void vpod_sys_label(char *buf, size_t cap, const char *sys_name, int accurate, int capture);
void vpod_battery_label(char *buf, size_t cap, int passthrough, int present, int percent);
int  vpod_get_more_parse(const char *tsv, VpodGetMoreRow *rows, int max_rows);
int  vpod_get_more_update_count(const VpodGetMoreRow *rows, int count);
int  vpod_get_more_excluded(const char *id);
int  vpod_settings_get_bool(const char *path, const char *key, int def);
int  vpod_settings_get_int(const char *path, const char *key, int def);
int  vpod_settings_set_bool(const char *path, const char *key, int val);
int  vpod_settings_set_int(const char *path, const char *key, int val);

/* Standard XInput bitmasks kept portable so POSIX tests cover the mapper. */
enum {
    VPOD_PAD_DPAD_UP    = 0x0001,
    VPOD_PAD_DPAD_DOWN  = 0x0002,
    VPOD_PAD_DPAD_LEFT  = 0x0004,
    VPOD_PAD_DPAD_RIGHT = 0x0008,
    VPOD_PAD_START      = 0x0010,
    VPOD_PAD_LB         = 0x0100,
    VPOD_PAD_RB         = 0x0200,
    VPOD_PAD_A          = 0x1000,
    VPOD_PAD_B          = 0x2000,
    VPOD_PAD_X          = 0x4000,
    VPOD_PAD_Y          = 0x8000
};

enum {
    VPOD_PAD_ACT_NONE = 0,
    VPOD_PAD_ACT_BYTE,        /* value: runner key byte */
    VPOD_PAD_ACT_QUICK_MENU,  /* Start pressed */
    VPOD_PAD_ACT_REWIND_BACK  /* LT crossed threshold */
};

typedef struct {
    unsigned prev_buttons;
    int      prev_lt;
    int      stick_raw;
    int      stick_active;
} VpodGamepadState;

typedef struct {
    int kind;
    int value;
} VpodGamepadAction;

int  vpod_gamepad_step(VpodGamepadState *st, unsigned buttons,
                       unsigned char lt, short rx, short ry,
                       VpodGamepadAction *out, int max_out);

#ifdef __cplusplus
}
#endif

#endif /* VPOD_INPUT_H */
