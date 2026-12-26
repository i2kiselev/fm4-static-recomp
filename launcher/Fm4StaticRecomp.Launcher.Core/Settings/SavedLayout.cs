// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
using System.Globalization;
using System.Security.Cryptography;
using Fm4StaticRecomp.Launcher.Core.Launch;
using Fm4StaticRecomp.Launcher.Core.Profiles;

namespace Fm4StaticRecomp.Launcher.Core.Settings;

internal sealed record SavedLayout(int Id, bool[] Switches)
{
    internal static bool IsRecordFolder(string name) =>
        name.Equals(WheelLayout.Folder, StringComparison.OrdinalIgnoreCase) ||
        name.Equals(ControllerLayout.Folder, StringComparison.OrdinalIgnoreCase);

    internal static SavedLayout? Read(Profile? profile, string commandLine, string folder, int layouts, int switches)
    {
        if (profile is null) return null;
        var options = LaunchArguments.SplitCommandLine(commandLine);
        string? identity = null;
        for (var i = 0; i < options.Count; i++)
        {
            var option = options[i].Split('=', 2);
            if (option[0] is "--user_data_root" or "--no-user_data_root" or "--no-user_xuid") return null;
            if (option[0] != "--user_xuid") continue;
            if (identity is not null) return null;
            if (option.Length == 2) identity = option[1];
            else if (++i < options.Count && !options[i].StartsWith("--", StringComparison.Ordinal)) identity = options[i];
            else return null;
        }
        var requested = identity ?? profile.Xuid;

        // Match the SDK's UserProfile::ParseXuid fallback for unusable offline identities.
        if (requested?.StartsWith("0x", StringComparison.OrdinalIgnoreCase) == true) requested = requested[2..];
        var xuid = requested?.Length == 16 && ulong.TryParse(requested, NumberStyles.AllowHexSpecifier,
            CultureInfo.InvariantCulture, out var value) && value != 0 && (value & 0x00C0000000000000UL) == 0
            ? value.ToString("X16") : ProfileStore.SaveXuid;
        try
        {
            using var record = File.OpenRead(Path.Combine(profile.User, folder, xuid + ".txt"));
            if (record.Length > 128) return null;
            using var reader = new StreamReader(record);
            var fields = reader.ReadToEnd().TrimEnd('\r', '\n').Split(' ');
            if (fields.Length != switches + 2 || fields[0].Length is < 1 or > 2
                || !int.TryParse(fields[0], NumberStyles.None, CultureInfo.InvariantCulture, out var id)
                || id >= layouts || fields[0] != id.ToString(CultureInfo.InvariantCulture)
                || fields[1..^1].Any(f => f is not ("0" or "1"))) return null;
            using var save = File.OpenRead(Path.Combine(profile.User, xuid, "4D530910", "00000001", "ForzaProfile", "ForzaProfile"));
            if (save.Length == 0 || !Convert.ToHexString(SHA256.HashData(save)).Equals(fields[^1], StringComparison.OrdinalIgnoreCase))
                return null;
            return new(id, fields[1..^1].Select(f => f == "1").ToArray());
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { return null; }
    }
}
