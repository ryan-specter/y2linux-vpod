/* System Media Transport Controls (SMTC) and media keys for vPod on Windows.
 *
 * The WinRT interfaces are called through their published ABI (vtable order
 * and IIDs), so the host needs no C++/WinRT projections: the module gets the
 * ISystemMediaTransportControlsInterop factory for the window, subscribes to
 * ButtonPressed and publishes the guest's Now Playing state through the
 * display updater. When SMTC is not available (older Windows, session
 * without media controls) the keyboard media keys are registered as window
 * hotkeys instead. */
#ifdef _WIN32

#include "vpod_smtc.h"
#include "vpod_media.h"

#include <windows.h>
#include <winstring.h>
#include <roapi.h>

#include <stdio.h>
#include <string.h>

#define VPOD_SMTC_IID_STR "Windows.Media.SystemMediaTransportControls"

static const GUID VPOD_IID_SMTC = {
    0x99fa3ff4, 0x1742, 0x42a6,
    { 0x90, 0x2e, 0x08, 0x7d, 0x41, 0xf9, 0x65, 0xec }
};
static const GUID VPOD_IID_SMTC_INTEROP = {
    0xddb0472d, 0xc911, 0x4a1f,
    { 0x86, 0xd9, 0xdc, 0x3d, 0x71, 0xa9, 0x5f, 0x5a }
};
static const GUID VPOD_IID_MUSIC_PROPS2 = {
    0x00368462, 0x97d3, 0x44b9,
    { 0xb0, 0x0f, 0x00, 0x8a, 0xfc, 0xef, 0xaf, 0x18 }
};

#define IUNKNOWN_QI 0
#define IUNKNOWN_ADDREF 1
#define IUNKNOWN_RELEASE 2

#define SMTC_GET_PLAYBACK_STATUS 6
#define SMTC_PUT_PLAYBACK_STATUS 7
#define SMTC_GET_DISPLAY_UPDATER 8
#define SMTC_GET_IS_ENABLED 10
#define SMTC_PUT_IS_ENABLED 11
#define SMTC_PUT_IS_PLAY_ENABLED 13
#define SMTC_PUT_IS_STOP_ENABLED 15
#define SMTC_PUT_IS_PAUSE_ENABLED 17
#define SMTC_PUT_IS_PREVIOUS_ENABLED 25
#define SMTC_PUT_IS_NEXT_ENABLED 27
#define SMTC_ADD_BUTTON_PRESSED 32
#define SMTC_REMOVE_BUTTON_PRESSED 33

#define UPD_PUT_TYPE 7
#define UPD_GET_MUSIC_PROPS 12
#define UPD_CLEAR_ALL 16
#define UPD_UPDATE 17

#define MUSIC_PUT_TITLE 7
#define MUSIC_PUT_ARTIST 11
#define MUSIC_PUT_ALBUM_TITLE 13

#define INTEROP_GET_FOR_WINDOW 6
#define ARGS_GET_BUTTON 6
#define HANDLER_INVOKE 3

#define VPOD_MEDIA_HOTKEY_BASE 0x5100u

typedef HRESULT (STDMETHODCALLTYPE *VpQiFn)(void *, const GUID *, void **);
typedef ULONG (STDMETHODCALLTYPE *VpRefFn)(void *);
typedef HRESULT (STDMETHODCALLTYPE *VpPutIntFn)(void *, int);
typedef HRESULT (STDMETHODCALLTYPE *VpPutByteFn)(void *, unsigned char);
typedef HRESULT (STDMETHODCALLTYPE *VpGetPtrFn)(void *, void **);
typedef HRESULT (STDMETHODCALLTYPE *VpPutStrFn)(void *, HSTRING);
typedef HRESULT (STDMETHODCALLTYPE *VpAddHandlerFn)(void *, void *, UINT64 *);
typedef HRESULT (STDMETHODCALLTYPE *VpRemoveHandlerFn)(void *, UINT64);
typedef HRESULT (STDMETHODCALLTYPE *VpNoArgFn)(void *);
typedef HRESULT (STDMETHODCALLTYPE *VpGetForWindowFn)(void *, HWND, const GUID *, void **);
typedef HRESULT (STDMETHODCALLTYPE *VpGetIntFn)(void *, int *);
typedef HRESULT (STDMETHODCALLTYPE *VpInvokeFn)(void *, void *, void *);

#define VP_VTBL(o) (*(void ***)(o))
#define VP_SLOT(o, n) (VP_VTBL(o)[(n)])
#define VP_RELEASE(o) do { if (o) ((VpRefFn)VP_SLOT(o, IUNKNOWN_RELEASE))(o); } while (0)

typedef struct {
    const void *vtbl;
    LONG refs;
} VpodButtonHandler;

static VpodButtonHandler g_handler;
static VpodMediaKeyCallback g_cb;
static void *g_user;
static HWND g_hwnd;
static void *g_smtc;
static UINT64 g_button_token;
static int g_hotkeys;
static int g_ready;

/* --- the ButtonPressed handler object we hand to SMTC ------------------- */

static HRESULT STDMETHODCALLTYPE handler_qi(void *self, const GUID *riid, void **out) {
    (void)riid;
    if (!out) return E_POINTER;
    *out = self;
    return S_OK;
}

static ULONG STDMETHODCALLTYPE handler_addref(void *self) {
    return (ULONG)InterlockedIncrement(&((VpodButtonHandler *)self)->refs);
}

static ULONG STDMETHODCALLTYPE handler_release(void *self) {
    return (ULONG)InterlockedDecrement(&((VpodButtonHandler *)self)->refs);
}

static HRESULT STDMETHODCALLTYPE handler_invoke(void *self, void *sender, void *args) {
    (void)self;
    (void)sender;
    if (!args || !g_cb) return S_OK;
    int button = -1;
    ((VpGetIntFn)VP_SLOT(args, ARGS_GET_BUTTON))(args, &button);
    int command = VPOD_MEDIA_NONE;
    switch (button) {
    case 0: command = VPOD_MEDIA_PLAY; break;      /* Play */
    case 1: command = VPOD_MEDIA_PAUSE; break;     /* Pause */
    case 2: command = VPOD_MEDIA_STOP; break;      /* Stop */
    case 6: command = VPOD_MEDIA_NEXT; break;      /* Next */
    case 7: command = VPOD_MEDIA_PREVIOUS; break;  /* Previous */
    default: break;
    }
    if (command) g_cb(command, g_user);
    return S_OK;
}

typedef struct {
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(void *, const GUID *, void **);
    ULONG (STDMETHODCALLTYPE *AddRef)(void *);
    ULONG (STDMETHODCALLTYPE *Release)(void *);
    HRESULT (STDMETHODCALLTYPE *Invoke)(void *, void *, void *);
} VpodButtonHandlerVtbl;

static const VpodButtonHandlerVtbl g_handler_vtbl = {
    handler_qi, handler_addref, handler_release, handler_invoke
};

/* --- HSTRING helper ----------------------------------------------------- */

static HSTRING make_hstring(const char *text) {
    HSTRING h = NULL;
    if (!text || !*text) return NULL;
    int wlen = MultiByteToWideChar(CP_UTF8, 0, text, -1, NULL, 0);
    if (wlen <= 1) return NULL;
    wchar_t *w = (wchar_t *)malloc((size_t)wlen * sizeof(wchar_t));
    if (!w) return NULL;
    MultiByteToWideChar(CP_UTF8, 0, text, -1, w, wlen);
    WindowsCreateString(w, (UINT32)(wlen - 1), &h);
    free(w);
    return h;
}

static void put_text(void *obj, int slot, const char *text) {
    HSTRING h = make_hstring(text);
    if (!h) return;
    ((VpPutStrFn)VP_SLOT(obj, slot))(obj, h);
    WindowsDeleteString(h);
}

/* --- public surface ----------------------------------------------------- */

int vpod_smtc_init(void *hwnd, VpodMediaKeyCallback cb, void *user) {
    g_hwnd = (HWND)hwnd;
    g_cb = cb;
    g_user = user;
    g_smtc = NULL;
    g_button_token = 0;
    g_hotkeys = 0;
    g_ready = 0;

    HRESULT hr = RoInitialize(RO_INIT_MULTITHREADED);
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) return -1;

    static const wchar_t cls[] = L"Windows.Media.SystemMediaTransportControls";
    HSTRING hcls = NULL;
    if (FAILED(WindowsCreateString(cls, (UINT32)(sizeof cls / sizeof cls[0] - 1), &hcls)))
        return -1;
    void *interop = NULL;
    hr = RoGetActivationFactory(hcls, &VPOD_IID_SMTC_INTEROP, &interop);
    WindowsDeleteString(hcls);
    if (FAILED(hr) || !interop) return -1;

    hr = ((VpGetForWindowFn)VP_SLOT(interop, INTEROP_GET_FOR_WINDOW))(
        interop, g_hwnd, &VPOD_IID_SMTC, &g_smtc);
    VP_RELEASE(interop);
    if (FAILED(hr) || !g_smtc) {
        g_smtc = NULL;
    } else {
        /* Enable the transport surface and the buttons the guest understands. */
        ((VpPutByteFn)VP_SLOT(g_smtc, SMTC_PUT_IS_ENABLED))(g_smtc, 1);
        ((VpPutByteFn)VP_SLOT(g_smtc, SMTC_PUT_IS_PLAY_ENABLED))(g_smtc, 1);
        ((VpPutByteFn)VP_SLOT(g_smtc, SMTC_PUT_IS_PAUSE_ENABLED))(g_smtc, 1);
        ((VpPutByteFn)VP_SLOT(g_smtc, SMTC_PUT_IS_STOP_ENABLED))(g_smtc, 1);
        ((VpPutByteFn)VP_SLOT(g_smtc, SMTC_PUT_IS_PREVIOUS_ENABLED))(g_smtc, 1);
        ((VpPutByteFn)VP_SLOT(g_smtc, SMTC_PUT_IS_NEXT_ENABLED))(g_smtc, 1);
        g_handler.vtbl = &g_handler_vtbl;
        g_handler.refs = 1;
        hr = ((VpAddHandlerFn)VP_SLOT(g_smtc, SMTC_ADD_BUTTON_PRESSED))(
            g_smtc, &g_handler, &g_button_token);
        if (FAILED(hr)) g_button_token = 0;
        g_ready = 1;
        return 0;
    }

    /* Fallback: the keyboard's media keys as window hotkeys. */
    static const struct { UINT vk; int command; } keys[] = {
        { VK_MEDIA_PLAY_PAUSE, VPOD_MEDIA_PLAYPAUSE },
        { VK_MEDIA_NEXT_TRACK, VPOD_MEDIA_NEXT },
        { VK_MEDIA_PREV_TRACK, VPOD_MEDIA_PREVIOUS },
        { VK_MEDIA_STOP, VPOD_MEDIA_STOP }
    };
    for (int i = 0; i < 4; i++) {
        if (RegisterHotKey(g_hwnd, VPOD_MEDIA_HOTKEY_BASE + (UINT)i, MOD_NOREPEAT, keys[i].vk))
            g_hotkeys |= 1 << i;
    }
    g_ready = g_hotkeys != 0;
    return g_ready ? 0 : -1;
}

void vpod_smtc_shutdown(void) {
    if (g_smtc) {
        if (g_button_token)
            ((VpRemoveHandlerFn)VP_SLOT(g_smtc, SMTC_REMOVE_BUTTON_PRESSED))(g_smtc, g_button_token);
        VP_RELEASE(g_smtc);
        g_smtc = NULL;
    }
    if (g_hotkeys) {
        static const UINT ids[4] = {
            VPOD_MEDIA_HOTKEY_BASE + 0, VPOD_MEDIA_HOTKEY_BASE + 1,
            VPOD_MEDIA_HOTKEY_BASE + 2, VPOD_MEDIA_HOTKEY_BASE + 3
        };
        for (int i = 0; i < 4; i++)
            if (g_hotkeys & (1 << i)) UnregisterHotKey(g_hwnd, ids[i]);
        g_hotkeys = 0;
    }
    g_cb = NULL;
    g_user = NULL;
    g_ready = 0;
}

int vpod_smtc_ready(void) { return g_ready; }

int vpod_smtc_hotkey_command(unsigned id) {
    if (!g_hotkeys) return VPOD_MEDIA_NONE;
    switch (id) {
    case VPOD_MEDIA_HOTKEY_BASE + 0: return VPOD_MEDIA_PLAYPAUSE;
    case VPOD_MEDIA_HOTKEY_BASE + 1: return VPOD_MEDIA_NEXT;
    case VPOD_MEDIA_HOTKEY_BASE + 2: return VPOD_MEDIA_PREVIOUS;
    case VPOD_MEDIA_HOTKEY_BASE + 3: return VPOD_MEDIA_STOP;
    default: return VPOD_MEDIA_NONE;
    }
}

void vpod_smtc_set_playing(int playing) {
    if (!g_smtc) return;
    int status = playing ? 3 : 4; /* Playing | Paused */
    ((VpPutIntFn)VP_SLOT(g_smtc, SMTC_PUT_PLAYBACK_STATUS))(g_smtc, status);
}

void vpod_smtc_set_metadata(const char *title, const char *artist, const char *album) {
    if (!g_smtc) return;
    void *upd = NULL;
    if (FAILED(((VpGetPtrFn)VP_SLOT(g_smtc, SMTC_GET_DISPLAY_UPDATER))(g_smtc, &upd)) || !upd)
        return;
    ((VpPutIntFn)VP_SLOT(upd, UPD_PUT_TYPE))(upd, 1); /* MediaPlaybackType.Music */
    void *props = NULL;
    if (SUCCEEDED(((VpGetPtrFn)VP_SLOT(upd, UPD_GET_MUSIC_PROPS))(upd, &props)) && props) {
        put_text(props, MUSIC_PUT_TITLE, title && *title ? title : "vPod");
        if (artist && *artist) put_text(props, MUSIC_PUT_ARTIST, artist);
        if (album && *album) {
            void *props2 = NULL;
            if (SUCCEEDED(((VpQiFn)VP_SLOT(props, IUNKNOWN_QI))(props, &VPOD_IID_MUSIC_PROPS2, &props2)) && props2) {
                put_text(props2, MUSIC_PUT_ALBUM_TITLE, album);
                VP_RELEASE(props2);
            }
        }
        VP_RELEASE(props);
    }
    ((VpNoArgFn)VP_SLOT(upd, UPD_UPDATE))(upd);
    VP_RELEASE(upd);
}

void vpod_smtc_clear(void) {
    if (!g_smtc) return;
    void *upd = NULL;
    if (FAILED(((VpGetPtrFn)VP_SLOT(g_smtc, SMTC_GET_DISPLAY_UPDATER))(g_smtc, &upd)) || !upd)
        return;
    ((VpNoArgFn)VP_SLOT(upd, UPD_CLEAR_ALL))(upd);
    ((VpNoArgFn)VP_SLOT(upd, UPD_UPDATE))(upd);
    VP_RELEASE(upd);
    ((VpPutIntFn)VP_SLOT(g_smtc, SMTC_PUT_PLAYBACK_STATUS))(g_smtc, 2); /* Stopped */
}

#endif /* _WIN32 */
