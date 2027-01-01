using System;
using System.Runtime.InteropServices;

namespace VPodWindows;

/// <summary>Status snapshot from the engine (mirrors VpodEngineStatus in vpod_engine.h).</summary>
[StructLayout(LayoutKind.Sequential, CharSet = CharSet.Ansi)]
internal struct VpodEngineStatus
{
    public int running;
    public int store_build;
    public int system;
    [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 64)] public string system_label;
    public int hold;
    public int accurate;
    public int repriseos;
    public int play_mode;
    public int play_running;
    public int play_launched;
    public int play_expose;
    [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string play_status;
    public int backlight;
    public int playing;
    public int has_track;
    [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string title;
    [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string artist;
    [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string album;
    public int battery_present;
    public int battery_percent;
    public int battery_charging;
    public int battery_passthrough;
    public int gaming_enabled;
    public int gaming_valid;
    public int gaming_paused;
    public int rewind_frames;
    public int rewind_span_ms;
    [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 96)] public string gaming_summary;
    public int install_active;
    public int install_phase;
    public int install_pct;
    [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 200)] public string install_label;
    [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 256)] public string install_error;
    public int volume_pct;
    public int muted;
    public int media_ready;
}

/// <summary>Thin P/Invoke layer over vpod-engine.dll (src/vpod_engine.c).</summary>
internal static class VpodEngine
{
    private const string Dll = "vpod-engine";

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    internal static extern IntPtr vpod_engine_create();

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    internal static extern void vpod_engine_destroy(IntPtr engine);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    internal static extern int vpod_engine_start(IntPtr engine);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    internal static extern void vpod_engine_stop(IntPtr engine);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    internal static extern void vpod_engine_pump(IntPtr engine);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    internal static extern int vpod_engine_grab(IntPtr engine, IntPtr bgra, out uint seq);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    internal static extern void vpod_engine_key(IntPtr engine, int keyByte);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    internal static extern void vpod_engine_sector(IntPtr engine, int sector);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    internal static extern void vpod_engine_touch(IntPtr engine, int pos);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    internal static extern void vpod_engine_touch_lift(IntPtr engine);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    internal static extern void vpod_engine_status(IntPtr engine, out VpodEngineStatus status);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Ansi, EntryPoint = "vpod_engine_option")]
    internal static extern int vpod_engine_option(IntPtr engine, string key, string? value);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Ansi, EntryPoint = "vpod_engine_gaming")]
    internal static extern int vpod_engine_gaming(IntPtr engine, string verb, string? arg);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    internal static extern int vpod_engine_play_list(IntPtr engine, IntPtr text, UIntPtr cap);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Ansi, EntryPoint = "vpod_engine_play_launch")]
    internal static extern int vpod_engine_play_launch(IntPtr engine, string id);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    internal static extern int vpod_engine_play_shelf(IntPtr engine);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    internal static extern int vpod_engine_catalog(IntPtr engine, IntPtr text, UIntPtr cap);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Ansi, EntryPoint = "vpod_engine_install")]
    internal static extern int vpod_engine_install(IntPtr engine, int job, string? kind, string? id,
                                                   int remove, string? name, string? path);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    internal static extern void vpod_engine_install_ack(IntPtr engine);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    internal static extern int vpod_engine_update_reprise(IntPtr engine);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Ansi, EntryPoint = "vpod_engine_set_storage")]
    internal static extern int vpod_engine_set_storage(IntPtr engine, string location);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    internal static extern int vpod_engine_storage(IntPtr engine, IntPtr text, UIntPtr cap);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    internal static extern int vpod_engine_media_key(IntPtr engine, int command);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    internal static extern int vpod_engine_smtc_init(IntPtr engine, IntPtr hwnd);
}
