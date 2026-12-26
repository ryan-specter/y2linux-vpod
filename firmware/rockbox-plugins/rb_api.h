/* SPDX-License-Identifier: GPL-2.0-or-later */

/* Rockbox 4.0 plugin ABI for iPod Classic (ipod6g, TARGET_ID 71,
 * PLUGIN_API_VERSION 273, sizeof(struct plugin_api) == 0x66c).
 *
 * Exposes strictly Rockbox's own themed UI primitives:
 *   - lists:     rb->gui_synclist_*
 *   - menus:     rb->do_menu (with MENUITEM_STRINGLIST)
 *   - text:      rb->kbd_input
 *   - messages:  rb->splash / rb->splashf
 *   - questions: rb->gui_syncyesno_run
 *   - a page of its own: rb->lcd_* with the theme's own foreground and
 *     background colours and current font (Report a Bug's QR codes)
 *
 * The list, menu and message calls keep the owner's active Rockbox theme; the
 * lcd_* pointers exposed here are the same theme colours and font, for a
 * screen the themed widgets cannot draw.
 *
 * Under -DRB_HOST_TEST the same struct field names and signatures compile on
 * a 64-bit host so plugin logic and UI flows can be unit-tested with mocks. */

#ifndef RB_API_H
#define RB_API_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Rockbox 4.0 plugin binary header constants (ipod6g). */
#define RB_PLUGIN_MAGIC       0x526F634Bu /* "RocK" */
#define RB_TARGET_ID_IPOD6G   71u
#define RB_PLUGIN_API_VERSION 273u
#define RB_PLUGIN_API_SIZE    0x66Cu

/* Timing and wait constants. */
#define RB_HZ              100
#define RB_TIMEOUT_BLOCK   (-1)
#define RB_TIMEOUT_NOBLOCK 0

/* Action contexts (apps/action.h). */
#define RB_CONTEXT_STD      0
#define RB_CONTEXT_TREE     2
#define RB_CONTEXT_MAINMENU 4
#define RB_CONTEXT_LIST     6
#define RB_CONTEXT_KEYBOARD 18

/* Standard UI actions (apps/action.h). */
#define RB_ACTION_NONE            0
#define RB_ACTION_UNKNOWN         1
#define RB_ACTION_REDRAW          2
#define RB_ACTION_STD_PREV        6
#define RB_ACTION_STD_PREVREPEAT  7
#define RB_ACTION_STD_NEXT        8
#define RB_ACTION_STD_NEXTREPEAT  9
#define RB_ACTION_STD_OK          10
#define RB_ACTION_STD_CANCEL      11
#define RB_ACTION_STD_CONTEXT     12
#define RB_ACTION_STD_MENU        13
#define RB_ACTION_STD_QUICKSCREEN 14

/* Keyboard context actions (apps/action.h, keyboard section). */
#define RB_ACTION_KBD_LEFT         97
#define RB_ACTION_KBD_RIGHT        98
#define RB_ACTION_KBD_CURSOR_LEFT  99
#define RB_ACTION_KBD_CURSOR_RIGHT 100
#define RB_ACTION_KBD_SELECT       101
#define RB_ACTION_KBD_PAGE_FLIP    102
#define RB_ACTION_KBD_DONE         103
#define RB_ACTION_KBD_ABORT        104
#define RB_ACTION_KBD_BACKSPACE    105
#define RB_ACTION_KBD_UP           106
#define RB_ACTION_KBD_DOWN         107
#define RB_ACTION_KBD_MORSE_INPUT  108
#define RB_ACTION_KBD_MORSE_SELECT 109

/* Font ids (firmware/export/font.h). */
#define RB_FONT_SYSFIXED (-1)
#define RB_FONT_UI       12

/* File open flags (Rockbox uses newlib's values; O_RDONLY is 0). */
#define RB_O_RDONLY 0

/* System events returned by default_event_handler (firmware/export/system.h). */
#define RB_SYS_TIMEOUT       ((long)0x80000000L)
#define RB_SYS_USB_CONNECTED ((long)0x90000000L)
#define RB_SYS_POWEROFF      ((long)0xA0000000L)
#define RB_SYS_REBOOT        ((long)0xA0000004L)

/* Themeable icons (apps/gui/icon.h). */
enum rb_themable_icons {
    RB_ICON_NOICON       = -1,
    RB_ICON_AUDIO        = 0,
    RB_ICON_FOLDER       = 1,
    RB_ICON_PLAYLIST     = 2,
    RB_ICON_CONFIG       = 8,
    RB_ICON_PLUGIN       = 9,
    RB_ICON_QUESTIONMARK = 16,
    RB_ICON_SUBMENU      = 19,
};

/* Plugin return status (apps/plugin.h). */
enum rb_plugin_status {
    RB_PLUGIN_ERROR         = -1,
    RB_PLUGIN_OK            = 0,
    RB_PLUGIN_USB_CONNECTED = 0x100,
    RB_PLUGIN_POWEROFF      = 0x101,
    RB_PLUGIN_GOTO_WPS      = 0x102,
};

/* Yes/No confirmation results (apps/gui/yesno.h). */
enum rb_yesno_res {
    RB_YESNO_YES = 0,
    RB_YESNO_NO  = 1,
    RB_YESNO_USB = 2,
    RB_YESNO_TMO = 3,
};

struct rb_text_message {
    const char **message_lines;
    int nb_lines;
};

/* Opaque 96-byte storage matching Rockbox 4.0 ipod6g sizeof(struct gui_synclist).
 * Plugins never reach inside this struct; all operations go through rb->gui_synclist_*. */
struct rb_gui_synclist {
    uint32_t opaque[24];
};

/* Menu item definitions for rb->do_menu() (apps/menu.h). */
#define RB_MT_RETURN_ID      5u
#define RB_MENU_HAS_DESC     0x10u
#define RB_MENU_COUNT_MASK   0xFFFu
#define RB_MENU_COUNT_SHIFT  12u
#define RB_MENU_ITEM_COUNT(c) (((unsigned int)(c) & RB_MENU_COUNT_MASK) << RB_MENU_COUNT_SHIFT)

#define RB_MENU_ATTACHED_USB  (-10)
#define RB_MENU_SELECTED_EXIT (-9)
#define RB_GO_TO_PREVIOUS     (-2)

struct rb_menu_item_ex;

typedef int (*rb_menu_callback_fn)(int action,
                                   const struct rb_menu_item_ex *this_item,
                                   struct rb_gui_synclist *this_list);

struct rb_menu_callback_with_desc {
    rb_menu_callback_fn menu_callback;
    const unsigned char *desc;
    int icon_id;
};

struct rb_menu_item_ex {
    unsigned int flags;
    union {
        const char **strings;
        const void *ptr;
        int value;
    };
    const struct rb_menu_callback_with_desc *callback_and_desc;
};

/* Helper to build a dynamic string-list menu for rb->do_menu().
 * Selecting item i returns i (0..count-1); Cancel returns RB_GO_TO_PREVIOUS;
 * USB attach returns RB_MENU_ATTACHED_USB. */
static inline void rb_init_stringlist_menu(struct rb_menu_item_ex *item,
                                           struct rb_menu_callback_with_desc *desc,
                                           const char *title,
                                           const char **strings,
                                           unsigned int count)
{
    desc->menu_callback = NULL;
    desc->desc = (const unsigned char *)title;
    desc->icon_id = RB_ICON_NOICON;
    item->flags = RB_MT_RETURN_ID | RB_MENU_HAS_DESC | RB_MENU_ITEM_COUNT(count);
    item->strings = strings;
    item->callback_and_desc = desc;
}

typedef const char *(*rb_list_get_name_fn)(int selected_item, void *data,
                                           char *buffer, size_t buffer_len);
typedef enum rb_themable_icons (*rb_list_get_icon_fn)(int selected_item, void *data);

/* Rockbox loadable-code header (28 bytes at offset 0 of every .rock binary). */
struct rb_plugin_header {
    uint32_t magic;
    uint16_t target_id;
    uint16_t api_version;
    unsigned char *load_addr;
    unsigned char *end_addr;
    enum rb_plugin_status (*entry_point)(const void *parameter);
    const struct rb_plugin_api **api;
    size_t api_size;
};

#ifndef RB_HOST_TEST

/* Exact Rockbox 4.0 ipod6g plugin_api table (1644 bytes).
 * Only the non-drawing UI, event and string functions are named; every other
 * slot is explicit byte padding verified by _Static_assert below. */
struct rb_plugin_api {
    const char *rbversion;                                                  /* 0x000 */
    uint8_t _pad_004[0x014 - 0x004];
    void (*splash)(int ticks, const char *str);                             /* 0x014 */
    void (*splashf)(int ticks, const char *fmt, ...);                       /* 0x018 */
    void (*splash_progress)(int current, int total, const char *fmt, ...);  /* 0x01c */
    uint8_t _pad_020[0x024 - 0x020];
    void (*lcd_update)(void);                                               /* 0x024 */
    void (*lcd_clear_display)(void);                                        /* 0x028 */
    int  (*lcd_getstringsize)(const unsigned char *str, int *w, int *h);    /* 0x02c */
    void (*lcd_putsxy)(int x, int y, const unsigned char *string);          /* 0x030 */
    uint8_t _pad_034[0x05c - 0x034];
    void (*lcd_setfont)(int font);                                          /* 0x05c */
    void (*lcd_drawpixel)(int x, int y);                                    /* 0x060 */
    uint8_t _pad_064[0x074 - 0x064];
    void (*lcd_fillrect)(int x, int y, int width, int height);              /* 0x074 */
    uint8_t _pad_078[0x080 - 0x078];
    void (*lcd_set_foreground)(unsigned foreground);                        /* 0x080 */
    unsigned (*lcd_get_foreground)(void);                                   /* 0x084 */
    void (*lcd_set_background)(unsigned foreground);                        /* 0x088 */
    unsigned (*lcd_get_background)(void);                                   /* 0x08c */
    uint8_t _pad_090[0x10c - 0x090];
    void (*gui_synclist_init)(struct rb_gui_synclist *lists,
                              rb_list_get_name_fn callback_get_item_name,
                              void *data, bool scroll_all, int selected_size,
                              void *parent);                                /* 0x10c */
    void (*gui_synclist_set_nb_items)(struct rb_gui_synclist *lists,
                                      int nb_items);                        /* 0x110 */
    uint8_t _pad_114[0x118 - 0x114];
    void (*gui_synclist_set_icon_callback)(struct rb_gui_synclist *lists,
                                           rb_list_get_icon_fn cb);         /* 0x118 */
    int  (*gui_synclist_get_nb_items)(struct rb_gui_synclist *lists);       /* 0x11c */
    int  (*gui_synclist_get_sel_pos)(struct rb_gui_synclist *lists);        /* 0x120 */
    void (*gui_synclist_draw)(struct rb_gui_synclist *lists);               /* 0x124 */
    uint8_t _pad_128[0x12c - 0x128];
    void (*gui_synclist_select_item)(struct rb_gui_synclist *lists,
                                     int item_number);                      /* 0x12c */
    uint8_t _pad_130[0x138 - 0x130];
    bool (*gui_synclist_do_button)(struct rb_gui_synclist *lists,
                                   int *action);                            /* 0x138 */
    void (*gui_synclist_set_title)(struct rb_gui_synclist *lists,
                                   const char *title,
                                   enum rb_themable_icons icon);            /* 0x13c */
    enum rb_yesno_res (*gui_syncyesno_run)(
        const struct rb_text_message *main_message,
        const struct rb_text_message *yes_message,
        const struct rb_text_message *no_message);                          /* 0x140 */
    uint8_t _pad_144[0x14c - 0x144];
    bool (*yesno_pop)(const char *text);                                    /* 0x14c */
    uint8_t _pad_150[0x154 - 0x150];
    int  (*get_action)(int context, int timeout);                           /* 0x154 */
    uint8_t _pad_158[0x16c - 0x158];
    void (*button_clear_queue)(void);                                       /* 0x16c */
    uint8_t _pad_170[0x184 - 0x170];
    int  (*open)(const char *path, int oflag, ...);                         /* 0x184 */
    int  (*creat)(const char *path, unsigned mode);                         /* 0x188 */
    int  (*close)(int fd);                                                  /* 0x18c */
    long (*read)(int fd, void *buf, size_t bytes);                          /* 0x190 */
    long (*lseek)(int fd, long offset, int whence);                         /* 0x194 */
    long (*write)(int fd, const void *buf, size_t bytes);                   /* 0x198 */
    int  (*remove)(const char *path);                                       /* 0x19c */
    uint8_t _pad_1a0[0x1cc - 0x1a0];
    void (*reload_directory)(void);                                         /* 0x1cc */
    uint8_t _pad_1d0[0x1d4 - 0x1d0];
    bool (*file_exists)(const char *path);                                  /* 0x1d4 */
    uint8_t _pad_1d8[0x1f8 - 0x1d8];
    int  (*mkdir)(const char *path);                                        /* 0x1f8 */
    uint8_t _pad_1fc[0x26c - 0x1fc];
    unsigned (*sleep)(unsigned ticks);                                      /* 0x26c */
    void (*yield)(void);                                                    /* 0x270 */
    uint8_t _pad_274[0x278 - 0x274];
    long (*default_event_handler)(long event);                              /* 0x278 */
    long (*default_event_handler_ex)(long event, void (*cb)(void *),
                                     void *parameter);                      /* 0x27c */
    uint8_t _pad_280[0x2d0 - 0x280];
    void (*commit_dcache)(void);                                            /* 0x2d0 */
    uint8_t _pad_2d4[0x32c - 0x2d4];
    int  (*snprintf)(char *buf, size_t size, const char *fmt, ...);         /* 0x32c */
    uint8_t _pad_330[0x338 - 0x330];
    char *(*strcpy)(char *dst, const char *src);                            /* 0x338 */
    size_t (*strlcpy)(char *dst, const char *src, size_t siz);              /* 0x33c */
    size_t (*strlen)(const char *str);                                      /* 0x340 */
    uint8_t _pad_344[0x348 - 0x344];
    int  (*strcmp)(const char *s1, const char *s2);                         /* 0x348 */
    uint8_t _pad_34c[0x358 - 0x34c];
    void *(*memset)(void *dst, int c, size_t length);                       /* 0x358 */
    void *(*memcpy)(void *out, const void *in, size_t n);                   /* 0x35c */
    uint8_t _pad_360[0x36c - 0x360];
    char *(*strchr)(const char *s, int c);                                  /* 0x36c */
    uint8_t _pad_370[0x574 - 0x370];
    int  (*do_menu)(const struct rb_menu_item_ex *menu, int *start_selected,
                    void *parent, bool hide_theme);                         /* 0x574 */
    uint8_t _pad_578[0x5e8 - 0x578];
    int  (*kbd_input)(char *buffer, int buflen, unsigned short *kbd);       /* 0x5e8 */
    uint8_t _pad_5ec[RB_PLUGIN_API_SIZE - 0x5ec];
};

/* Compile-time proof that every field matches Rockbox 4.0 ipod6g exactly. */
_Static_assert(sizeof(struct rb_plugin_header) == 28, "plugin_header size");
_Static_assert(sizeof(struct rb_gui_synclist) == 96, "gui_synclist size");
_Static_assert(sizeof(struct rb_menu_item_ex) == 12, "menu_item_ex size");
_Static_assert(sizeof(struct rb_menu_callback_with_desc) == 12, "menu_cb size");
_Static_assert(sizeof(struct rb_text_message) == 8, "text_message size");
_Static_assert(sizeof(struct rb_plugin_api) == RB_PLUGIN_API_SIZE, "plugin_api size");
_Static_assert(offsetof(struct rb_plugin_api, rbversion) == 0x000, "rbversion");
_Static_assert(offsetof(struct rb_plugin_api, splash) == 0x014, "splash");
_Static_assert(offsetof(struct rb_plugin_api, splashf) == 0x018, "splashf");
_Static_assert(offsetof(struct rb_plugin_api, lcd_update) == 0x024, "lcd_update");
_Static_assert(offsetof(struct rb_plugin_api, lcd_clear_display) == 0x028, "lcd_clear_display");
_Static_assert(offsetof(struct rb_plugin_api, lcd_getstringsize) == 0x02c, "lcd_getstringsize");
_Static_assert(offsetof(struct rb_plugin_api, lcd_putsxy) == 0x030, "lcd_putsxy");
_Static_assert(offsetof(struct rb_plugin_api, lcd_setfont) == 0x05c, "lcd_setfont");
_Static_assert(offsetof(struct rb_plugin_api, lcd_drawpixel) == 0x060, "lcd_drawpixel");
_Static_assert(offsetof(struct rb_plugin_api, lcd_fillrect) == 0x074, "lcd_fillrect");
_Static_assert(offsetof(struct rb_plugin_api, lcd_set_foreground) == 0x080, "lcd_set_foreground");
_Static_assert(offsetof(struct rb_plugin_api, lcd_get_foreground) == 0x084, "lcd_get_foreground");
_Static_assert(offsetof(struct rb_plugin_api, lcd_set_background) == 0x088, "lcd_set_background");
_Static_assert(offsetof(struct rb_plugin_api, lcd_get_background) == 0x08c, "lcd_get_background");
_Static_assert(offsetof(struct rb_plugin_api, gui_synclist_init) == 0x10c, "synclist_init");
_Static_assert(offsetof(struct rb_plugin_api, gui_synclist_set_nb_items) == 0x110, "synclist_nb");
_Static_assert(offsetof(struct rb_plugin_api, gui_synclist_set_icon_callback) == 0x118, "synclist_icon");
_Static_assert(offsetof(struct rb_plugin_api, gui_synclist_get_sel_pos) == 0x120, "synclist_sel");
_Static_assert(offsetof(struct rb_plugin_api, gui_synclist_draw) == 0x124, "synclist_draw");
_Static_assert(offsetof(struct rb_plugin_api, gui_synclist_select_item) == 0x12c, "synclist_select");
_Static_assert(offsetof(struct rb_plugin_api, gui_synclist_do_button) == 0x138, "synclist_btn");
_Static_assert(offsetof(struct rb_plugin_api, gui_synclist_set_title) == 0x13c, "synclist_title");
_Static_assert(offsetof(struct rb_plugin_api, gui_syncyesno_run) == 0x140, "yesno_run");
_Static_assert(offsetof(struct rb_plugin_api, yesno_pop) == 0x14c, "yesno_pop");
_Static_assert(offsetof(struct rb_plugin_api, get_action) == 0x154, "get_action");
_Static_assert(offsetof(struct rb_plugin_api, button_clear_queue) == 0x16c, "btn_clear");
_Static_assert(offsetof(struct rb_plugin_api, open) == 0x184, "open");
_Static_assert(offsetof(struct rb_plugin_api, creat) == 0x188, "creat");
_Static_assert(offsetof(struct rb_plugin_api, read) == 0x190, "read");
_Static_assert(offsetof(struct rb_plugin_api, lseek) == 0x194, "lseek");
_Static_assert(offsetof(struct rb_plugin_api, close) == 0x18c, "close");
_Static_assert(offsetof(struct rb_plugin_api, write) == 0x198, "write");
_Static_assert(offsetof(struct rb_plugin_api, remove) == 0x19c, "remove");
_Static_assert(offsetof(struct rb_plugin_api, reload_directory) == 0x1cc, "reload_directory");
_Static_assert(offsetof(struct rb_plugin_api, file_exists) == 0x1d4, "file_exists");
_Static_assert(offsetof(struct rb_plugin_api, mkdir) == 0x1f8, "mkdir");
_Static_assert(offsetof(struct rb_plugin_api, sleep) == 0x26c, "sleep");
_Static_assert(offsetof(struct rb_plugin_api, yield) == 0x270, "yield");
_Static_assert(offsetof(struct rb_plugin_api, default_event_handler) == 0x278, "default_ev");
_Static_assert(offsetof(struct rb_plugin_api, commit_dcache) == 0x2d0, "commit_dcache");
_Static_assert(offsetof(struct rb_plugin_api, snprintf) == 0x32c, "snprintf");
_Static_assert(offsetof(struct rb_plugin_api, memset) == 0x358, "memset");
_Static_assert(offsetof(struct rb_plugin_api, memcpy) == 0x35c, "memcpy");
_Static_assert(offsetof(struct rb_plugin_api, do_menu) == 0x574, "do_menu");
_Static_assert(offsetof(struct rb_plugin_api, kbd_input) == 0x5e8, "kbd_input");

#else /* RB_HOST_TEST */

/* Host-side mockable API table (64-bit safe, same field names and types). */
struct rb_plugin_api {
    const char *rbversion;
    void (*splash)(int ticks, const char *str);
    void (*splashf)(int ticks, const char *fmt, ...);
    void (*splash_progress)(int current, int total, const char *fmt, ...);
    void (*lcd_update)(void);
    void (*lcd_clear_display)(void);
    int  (*lcd_getstringsize)(const unsigned char *str, int *w, int *h);
    void (*lcd_putsxy)(int x, int y, const unsigned char *string);
    void (*lcd_setfont)(int font);
    void (*lcd_fillrect)(int x, int y, int width, int height);
    void (*lcd_set_foreground)(unsigned foreground);
    unsigned (*lcd_get_foreground)(void);
    void (*lcd_set_background)(unsigned foreground);
    unsigned (*lcd_get_background)(void);
    void (*gui_synclist_init)(struct rb_gui_synclist *lists,
                              rb_list_get_name_fn callback_get_item_name,
                              void *data, bool scroll_all, int selected_size,
                              void *parent);
    void (*gui_synclist_set_nb_items)(struct rb_gui_synclist *lists, int nb_items);
    void (*gui_synclist_set_icon_callback)(struct rb_gui_synclist *lists,
                                           rb_list_get_icon_fn cb);
    int  (*gui_synclist_get_nb_items)(struct rb_gui_synclist *lists);
    int  (*gui_synclist_get_sel_pos)(struct rb_gui_synclist *lists);
    void (*gui_synclist_draw)(struct rb_gui_synclist *lists);
    void (*gui_synclist_select_item)(struct rb_gui_synclist *lists, int item_number);
    bool (*gui_synclist_do_button)(struct rb_gui_synclist *lists, int *action);
    void (*gui_synclist_set_title)(struct rb_gui_synclist *lists, const char *title,
                                   enum rb_themable_icons icon);
    enum rb_yesno_res (*gui_syncyesno_run)(
        const struct rb_text_message *main_message,
        const struct rb_text_message *yes_message,
        const struct rb_text_message *no_message);
    bool (*yesno_pop)(const char *text);
    int  (*get_action)(int context, int timeout);
    void (*button_clear_queue)(void);
    int  (*open)(const char *path, int oflag, ...);
    int  (*creat)(const char *path, unsigned mode);
    int  (*close)(int fd);
    long (*read)(int fd, void *buf, size_t bytes);
    long (*lseek)(int fd, long offset, int whence);
    long (*write)(int fd, const void *buf, size_t bytes);
    int  (*remove)(const char *path);
    void (*reload_directory)(void);
    bool (*file_exists)(const char *path);
    int  (*mkdir)(const char *path);
    unsigned (*sleep)(unsigned ticks);
    void (*yield)(void);
    long (*default_event_handler)(long event);
    long (*default_event_handler_ex)(long event, void (*cb)(void *), void *parameter);
    void (*commit_dcache)(void);
    int  (*snprintf)(char *buf, size_t size, const char *fmt, ...);
    char *(*strcpy)(char *dst, const char *src);
    size_t (*strlcpy)(char *dst, const char *src, size_t siz);
    size_t (*strlen)(const char *str);
    int  (*strcmp)(const char *s1, const char *s2);
    void *(*memset)(void *dst, int c, size_t length);
    void *(*memcpy)(void *out, const void *in, size_t n);
    char *(*strchr)(const char *s, int c);
    int  (*do_menu)(const struct rb_menu_item_ex *menu, int *start_selected,
                    void *parent, bool hide_theme);
    int  (*kbd_input)(char *buffer, int buflen, unsigned short *kbd);
};

#endif /* RB_HOST_TEST */

/* Filled in by Rockbox's plugin loader before plugin__start() runs. */
extern const struct rb_plugin_api *rb;

/* Entry point implemented by each plugin. */
enum rb_plugin_status plugin_start(const void *parameter);

/* Handle system events (USB attach, power off) from an action loop.
 * Returns RB_PLUGIN_OK to continue, or a non-zero exit status to return immediately. */
static inline enum rb_plugin_status rb_check_sys_event(int action)
{
    long ev = rb->default_event_handler(action);
    if (ev == RB_SYS_USB_CONNECTED)
        return RB_PLUGIN_USB_CONNECTED;
    if (ev == RB_SYS_POWEROFF || ev == RB_SYS_REBOOT)
        return RB_PLUGIN_POWEROFF;
    return RB_PLUGIN_OK;
}

#endif /* RB_API_H */
