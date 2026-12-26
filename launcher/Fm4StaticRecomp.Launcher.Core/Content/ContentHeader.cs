// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
using System.Buffers.Binary;
using System.Text;

namespace Fm4StaticRecomp.Launcher.Core.Content;

// The `<file name>.header` the SDK keeps beside each content folder (ContentManager::
// WriteContentHeaderFile): XCONTENT_AGGREGATE_DATA, big-endian, then the licence mask as a
// little-endian u32 when the content has one. The game cannot open content without it.
public static class ContentHeader
{
    public const uint SaveGame = 1;
    public const uint Marketplace = 2;
    private const int Size = 0x148;
    private const int DisplayNameOffset = 0x08;
    private const int DisplayNameChars = 128;
    private const int FileNameOffset = 0x108;
    private const int FileNameChars = 42;
    private const int TitleIdOffset = 0x140;
    private const uint DeviceId = 1;
    private const uint TitleId = 0x4D530910;

    internal static (string FileName, string DisplayName)? ReadMarketplace(string path)
    {
        Span<byte> header = stackalloc byte[Size];
        using var stream = File.OpenRead(path);
        if (stream.ReadAtLeast(header, Size, throwOnEndOfStream: false) != Size ||
            BinaryPrimitives.ReadUInt32BigEndian(header[4..]) != Marketplace ||
            BinaryPrimitives.ReadUInt32BigEndian(header[TitleIdOffset..]) != TitleId)
            return null;
        var raw = header.Slice(FileNameOffset, FileNameChars).TrimEnd((byte)0);
        var id = Encoding.UTF8.GetString(raw);
        if (!raw.SequenceEqual(Encoding.UTF8.GetBytes(id))) return null;
        var name = Encoding.BigEndianUnicode.GetString(header.Slice(DisplayNameOffset, DisplayNameChars * 2)).Split('\0')[0];
        return (id, name);
    }

    public static byte[] Build(uint contentType, string displayName, string fileName, uint? licenseMask)
    {
        var header = new byte[Size + (licenseMask is null ? 0 : 4)];
        BinaryPrimitives.WriteUInt32BigEndian(header, DeviceId);
        BinaryPrimitives.WriteUInt32BigEndian(header.AsSpan(4), contentType);
        Encoding.BigEndianUnicode.GetBytes(displayName.AsSpan(0, Math.Min(displayName.Length, DisplayNameChars)),
            header.AsSpan(DisplayNameOffset));
        Encoding.ASCII.GetBytes(fileName.AsSpan(0, Math.Min(fileName.Length, FileNameChars)), header.AsSpan(FileNameOffset));
        BinaryPrimitives.WriteUInt32BigEndian(header.AsSpan(TitleIdOffset), TitleId);
        if (licenseMask is { } mask) BinaryPrimitives.WriteUInt32LittleEndian(header.AsSpan(Size), mask);
        return header;
    }

    // Xenia Canary keeps a save's whole container header (CON) in place of this one, and the SDK
    // reads only this layout: the game then lists the save with no file name. Null for any other
    // header (the SDK's own, Xenia Edge's, which is the same, or a DLC's, whose licence it would lose).
    public static byte[]? FromContainer(byte[] container, uint contentType, string fileName)
    {
        const int containerDisplayNameOffset = 0x411;
        const int containerDisplayNameBytes = 0x80;
        if (container.Length < containerDisplayNameOffset + containerDisplayNameBytes ||
            Encoding.ASCII.GetString(container, 0, 4) != "CON ") return null;
        var displayName = Encoding.BigEndianUnicode.GetString(container, containerDisplayNameOffset, containerDisplayNameBytes)
            .Split('\0')[0];
        return Build(contentType, displayName, fileName, null);
    }
}
