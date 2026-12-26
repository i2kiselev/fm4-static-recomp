// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
using System.Runtime.InteropServices;

namespace Fm4StaticRecomp.Launcher.Core.Platform;

internal static partial class UnixMount
{
    // A bind mount can have the same device number as its parent.
    internal static bool IsMountPoint(string path)
    {
        try
        {
            if (OperatingSystem.IsMacOS())
            {
                const uint attrDirMountStatus = 4, dirMntStatusMntPoint = 1;
                var request = new AttrList { BitmapCount = 5, Directory = attrDirMountStatus };
                if (GetAttrList(path, in request, out var status, 8, 0) == 0 && status.Length == 8)
                    return (status.Flags & dirMntStatusMntPoint) != 0;
            }
            else if (OperatingSystem.IsLinux())
            {
                const int atFdcwd = -100;
                const ulong statxAttrMountRoot = 0x2000;
                if (Statx(atFdcwd, path, 0, 0, out var info) == 0 && (info.AttributesMask & statxAttrMountRoot) != 0)
                    return (info.Attributes & statxAttrMountRoot) != 0;
            }
        }
        catch (Exception error) when (error is EntryPointNotFoundException or DllNotFoundException)
        {
            throw new IOException("This system cannot check DLC mount points.", error);
        }
        throw new IOException($"Could not check whether this path is a mount point: {path}");
    }

    [StructLayout(LayoutKind.Explicit, Size = 256)]
    private struct StatxInfo
    {
        [FieldOffset(8)] public ulong Attributes;
        [FieldOffset(56)] public ulong AttributesMask;
    }

    [StructLayout(LayoutKind.Explicit, Size = 24)]
    private struct AttrList
    {
        [FieldOffset(0)] public ushort BitmapCount;
        [FieldOffset(12)] public uint Directory;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct MountStatus
    {
        public uint Length;
        public uint Flags;
    }

    [LibraryImport("libc", EntryPoint = "statx", StringMarshalling = StringMarshalling.Utf8)]
    private static partial int Statx(int dirfd, string path, int flags, uint mask, out StatxInfo info);

    [LibraryImport("libc", EntryPoint = "getattrlist", StringMarshalling = StringMarshalling.Utf8)]
    private static partial int GetAttrList(string path, in AttrList request, out MountStatus status, nuint size, uint options);
}
