// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
using System.IO.Compression;
using System.Security.Cryptography;
using Fm4StaticRecomp.Launcher.Core.Discs;
using Fm4StaticRecomp.Launcher.Core.Install;
using Fm4StaticRecomp.Launcher.Core.Settings;
using Fm4StaticRecomp.Launcher.Core.Setup;

namespace Fm4StaticRecomp.Launcher.Core.Updates;

public sealed class VersionStore(InstallLayout layout, LauncherSettings settings)
{
    private const string PayloadMarker = ".payload-sha256";
    private const string BuiltMarker = ".built-sha256";

    public string? Active => settings.ActiveVersion;
    public bool CanGoBack => settings.PreviousVersion is { } previous && Directory.Exists(layout.Source(previous));

    public string ResolveBuild(string version, string hash, SetupState state)
    {
        foreach (var key in new[] { settings.ActiveVersion, settings.PreviousVersion })
            if (key is not null && (key == version || key.StartsWith(version + ".", StringComparison.Ordinal)) &&
                IsBuilt(key, hash, state))
                return key;

        // A numeric fourth component keeps capability comparisons valid and CMake paths short.
        var revision = Convert.ToInt32(hash[..7], 16);
        var candidate = version;
        // A dormant profile can still have a pruned build's key as its last backup.
        while (state.BuiltVersions.Contains(candidate) || candidate == settings.ActiveVersion ||
               candidate == settings.PreviousVersion || Directory.Exists(layout.Source(candidate)) && !Matches(candidate, PayloadMarker, hash))
        {
            if (Completed(candidate, hash, state)) return candidate;
            candidate = $"{version}.{revision++}";
        }
        return candidate;
    }

    private bool Matches(string key, string marker, string hash)
    {
        var path = Path.Combine(layout.Source(key), marker);
        return File.Exists(path) && File.ReadAllText(path).Trim() == hash;
    }

    public bool IsBuilt(string key, string hash, SetupState state) =>
        (key == settings.ActiveVersion || key == settings.PreviousVersion) && Completed(key, hash, state);

    internal bool Completed(string key, string hash, SetupState state) =>
        state.BuiltVersions.Contains(key) && Matches(key, BuiltMarker, hash) && File.Exists(layout.GameExecutable(key));

    internal void RecordBuild(string key, string hash) =>
        File.WriteAllText(Path.Combine(layout.Source(key), BuiltMarker), hash);

    public async Task<string> ExtractPayloadAsync(string zip, string version, CancellationToken cancellation, string? expectedHash = null)
    {
        var destination = layout.Source(version);
        await using var stream = File.OpenRead(zip);
        var hash = Convert.ToHexString(await SHA256.HashDataAsync(stream, cancellation));
        if (expectedHash is not null && hash != expectedHash)
            throw new InvalidDataException("The source ZIP changed. Close and reopen the launcher.");
        stream.Position = 0;
        using var archive = new ZipArchive(stream);
        var marker = Path.Combine(destination, PayloadMarker);
        if (File.Exists(marker) && (await File.ReadAllTextAsync(marker, cancellation)).Trim() == hash)
        {
            // A cleanup tool may delete a folder from an unchanged payload (#99: one wiping every
            // shader_cache folder); restoring only the missing files keeps the build up to date.
            await Task.Run(() => RestoreMissing(archive, destination), cancellation);
            return hash;
        }
        Directory.CreateDirectory(destination);
        await Task.Run(() =>
        {
            archive.ExtractToDirectory(destination, overwriteFiles: true);
            // Reproducible ZIP timestamps may predate objects from an earlier payload
            // with the same version. Make the extracted sources trigger a rebuild.
            var extractedAt = DateTime.UtcNow;
            foreach (var entry in archive.Entries)
                if (entry.Name.Length != 0)
                    File.SetLastWriteTimeUtc(Path.Combine(destination, entry.FullName), extractedAt);
        }, cancellation);
        await File.WriteAllTextAsync(marker, hash + "\n", cancellation);
        return hash;
    }

    private static void RestoreMissing(ZipArchive archive, string destination)
    {
        foreach (var entry in archive.Entries)
        {
            if (entry.Name.Length == 0) continue;
            var target = SafePath.Combine(destination, entry.FullName);
            if (File.Exists(target)) continue;
            Directory.CreateDirectory(Path.GetDirectoryName(target)!);
            entry.ExtractToFile(target);
            File.SetLastWriteTimeUtc(target, DateTime.UtcNow);
        }
    }

    public void Activate(string version)
    {
        var old = (settings.ActiveVersion, settings.PreviousVersion);
        if (settings.ActiveVersion != version)
        {
            settings.PreviousVersion = settings.ActiveVersion;
            settings.ActiveVersion = version;
        }
        try { settings.Save(); }
        catch
        {
            (settings.ActiveVersion, settings.PreviousVersion) = old;
            throw;
        }
    }

    // Deletes the versions older than the previous one; returns the folders it could not delete
    // (a file held open). A build tree is gigabytes: run it off the UI thread.
    public IReadOnlyList<string> Prune()
    {
        var keep = new HashSet<string?>([settings.ActiveVersion, settings.PreviousVersion]);
        var left = new List<string>();
        foreach (var parent in new[] { Path.Combine(layout.Root, "source"), Path.Combine(layout.Root, "cache") })
        {
            if (!Directory.Exists(parent)) continue;
            foreach (var folder in Directory.GetDirectories(parent))
            {
                if (keep.Contains(Path.GetFileName(folder))) continue;
                try { DeleteTree(folder); }
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { left.Add(folder); }
            }
        }
        return left;
    }

    // Git writes its packs read-only (the SDK clone in .local), and a recursive delete stops at them.
    private static void DeleteTree(string folder)
    {
        foreach (var file in Directory.EnumerateFiles(folder, "*", new EnumerationOptions { RecurseSubdirectories = true, AttributesToSkip = 0 }))
            if (File.GetAttributes(file).HasFlag(FileAttributes.ReadOnly)) File.SetAttributes(file, FileAttributes.Normal);
        Directory.Delete(folder, recursive: true);
    }

    public void GoBack()
    {
        if (!CanGoBack) throw new InvalidOperationException("There is no previous version to go back to.");
        (settings.ActiveVersion, settings.PreviousVersion) = (settings.PreviousVersion, settings.ActiveVersion);
        settings.Save();
    }
}
