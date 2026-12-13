// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
using System.Globalization;

namespace Fm4StaticRecomp.Launcher.Core.Install;

public static class SpaceCheck
{
    public const long Disc1 = 7_600_000_000;
    public const long Disc2 = 2_800_000_000;
    // Measured on a fresh install: 1.4 GB of tools, plus the LLVM archive while it unpacks.
    public const long Toolchain = 2_000_000_000;
    // The source, the prebuilt SDK and the build: 0.97 GB.
    public const long Version = 1_200_000_000;
    // Project Forza Plus 4's 20 packages (which stand in for Disc 2) and its cached modes: 9.55 GB.
    public const long Pfp4Content = 9_700_000_000;
    public const long Margin = 2_000_000_000;

    public static long Needed(bool disc1, bool disc2, bool toolchain, bool version, bool pfp4Content) =>
        (disc1 ? Disc1 : 0) + (disc2 ? Disc2 : 0) + (toolchain ? Toolchain : 0) + (version ? Version : 0) +
        (pfp4Content ? Pfp4Content : 0) + Margin;

    private const long GiB = 1L << 30;
    public const long LinuxBuild = 13 * GiB;
    public const long LinuxUpdate = 5 * GiB;

    public static long LinuxNeeded(bool disc1, bool disc2, bool version, bool pfp4Content)
    {
        var content = (disc1 ? 8 * GiB : 0) + (disc2 ? Disc2 : 0) + (pfp4Content ? Pfp4Content : 0);
        // Linux builds its own SDK. LinuxBuild already includes the 2 GiB reserve.
        return content + (version ? LinuxBuild : content > 0 ? 2 * GiB : 0);
    }

    public static string LinuxFigures(long needed, long free) =>
        string.Create(CultureInfo.InvariantCulture,
            $"{Math.Ceiling(needed * 10d / GiB) / 10:0.#} GiB needed, {Math.Floor(free * 10d / GiB) / 10:0.#} GiB free.");

    public static string? Problem(string root, long needed, Func<string, long> freeBytes, bool linux = false)
    {
        var free = freeBytes(root);
        if (free >= needed) return null;
        if (linux) return $"Too little space in {root}. {LinuxFigures(needed, free)}";
        return string.Create(CultureInfo.InvariantCulture,
            $"The drive of {root} has too little free space: setup needs {needed / 1e9:0.0} GB, {free / 1e9:0.0} GB free.");
    }
}
