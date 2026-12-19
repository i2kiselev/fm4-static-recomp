// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
using System.Runtime.InteropServices;
using Avalonia.Controls;

namespace Fm4StaticRecomp.Launcher;

// The refresh rate and size of the display a window is on, as the game reads the rate
// (src\ui\graphics_page.cpp DisplayRefreshHz); null when they cannot be read (remote desktop).
public static class DisplayInfo
{
    private const int DefaultToNearest = 2;
    private const int DefaultToPrimary = 1;
    private const int CurrentSettings = -1;
    private const int EffectiveDpi = 0;
    private const int MediumDpi = 96;

    public static int? RefreshHz(TopLevel? window) => Mode(window) is { DisplayFrequency: > 1 } mode ? mode.DisplayFrequency : null;

    // The display mode's size, which the game's fullscreen output takes.
    public static (int Width, int Height)? Size(TopLevel? window) =>
        Mode(window) is { PelsWidth: > 0, PelsHeight: > 0 } mode ? (mode.PelsWidth, mode.PelsHeight) : null;

    // The scale of the primary display, where the game's window opens; 96 is 100 %.
    public static int PrimaryDpi()
    {
        if (!OperatingSystem.IsWindows()) return MediumDpi;
        return GetDpiForMonitor(PrimaryMonitor(), EffectiveDpi, out var dpi, out _) == 0 && dpi > 0 ? (int)dpi : MediumDpi;
    }

    public static (int Width, int Height)? PrimarySize() =>
        OperatingSystem.IsWindows() && Mode(PrimaryMonitor()) is { PelsWidth: > 0, PelsHeight: > 0 } mode ? (mode.PelsWidth, mode.PelsHeight) : null;

    // A laptop can render on a GPU other than the one driving the launcher's screen.
    public static bool HasAmdAdapter()
    {
        if (!OperatingSystem.IsWindows()) return false;
        var adapter = new DisplayDevice { Size = Marshal.SizeOf<DisplayDevice>() };
        for (uint i = 0; EnumDisplayDevices(null, i, ref adapter, 0); i++)
            if (adapter.DeviceId.StartsWith(@"PCI\VEN_1002&", StringComparison.OrdinalIgnoreCase)) return true;
        return false;
    }

    private static nint PrimaryMonitor() => MonitorFromPoint(0, DefaultToPrimary);

    private static DevMode? Mode(TopLevel? window)
    {
        if (!OperatingSystem.IsWindows() || window?.TryGetPlatformHandle()?.Handle is not { } handle) return null;
        return Mode(MonitorFromWindow(handle, DefaultToNearest));
    }

    private static DevMode? Mode(nint handle)
    {
        var monitor = new MonitorInfoEx { Size = Marshal.SizeOf<MonitorInfoEx>() };
        if (!GetMonitorInfo(handle, ref monitor)) return null;
        var mode = new DevMode { Size = (short)Marshal.SizeOf<DevMode>() };
        return EnumDisplaySettings(monitor.DeviceName, CurrentSettings, ref mode) ? mode : null;
    }

    [DllImport("user32.dll")]
    private static extern nint MonitorFromWindow(nint window, int flags);

    [DllImport("user32.dll")]
    private static extern nint MonitorFromPoint(long point, int flags);

    [DllImport("shcore.dll")]
    private static extern int GetDpiForMonitor(nint monitor, int type, out uint dpiX, out uint dpiY);

    [DllImport("user32.dll", CharSet = CharSet.Unicode, EntryPoint = "GetMonitorInfoW")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool GetMonitorInfo(nint monitor, ref MonitorInfoEx info);

    [DllImport("user32.dll", CharSet = CharSet.Unicode, EntryPoint = "EnumDisplaySettingsW")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool EnumDisplaySettings(string deviceName, int modeNumber, ref DevMode mode);

    [DllImport("user32.dll", CharSet = CharSet.Unicode, EntryPoint = "EnumDisplayDevicesW")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool EnumDisplayDevices(string? device, uint index, ref DisplayDevice adapter, uint flags);

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    private struct DisplayDevice
    {
        public int Size;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string Name;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string Description;
        public int StateFlags;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string DeviceId;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string DeviceKey;
    }

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    private struct MonitorInfoEx
    {
        public int Size;
        public Rect Monitor, Work;
        public int Flags;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string DeviceName;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct Rect { public int Left, Top, Right, Bottom; }

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    private struct DevMode
    {
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string DeviceName;
        public short SpecVersion, DriverVersion, Size, DriverExtra;
        public int Fields, PositionX, PositionY, DisplayOrientation, DisplayFixedOutput;
        public short Color, Duplex, YResolution, TTOption, Collate;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string FormName;
        public short LogPixels;
        public int BitsPerPel, PelsWidth, PelsHeight, DisplayFlags, DisplayFrequency;
        public int IcmMethod, IcmIntent, MediaType, DitherType, Reserved1, Reserved2, PanningWidth, PanningHeight;
    }
}
