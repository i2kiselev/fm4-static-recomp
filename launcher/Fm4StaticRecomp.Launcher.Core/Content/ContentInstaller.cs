// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
using System.Diagnostics;
using Fm4StaticRecomp.Launcher.Core.Discs;
using Fm4StaticRecomp.Launcher.Core.Install;
using Fm4StaticRecomp.Launcher.Core.Launch;
using Fm4StaticRecomp.Launcher.Core.Platform;
using Fm4StaticRecomp.Launcher.Core.Profiles;
using Fm4StaticRecomp.Launcher.Core.Setup;

namespace Fm4StaticRecomp.Launcher.Core.Content;

public sealed record InstalledPackage(string FileName, string DisplayName, bool FilesMissing);

public sealed class ContentInstaller(InstallLayout layout, IPlatform platform, SetupState setup)
{
    private string PackagesFolder => Path.Combine(layout.Content, "4D530910", "00000002");
    private string HeadersFolder => Path.Combine(layout.Content, "4D530910", "Headers", "00000002");
    private string NamesFile => Path.Combine(layout.Content, "names.toml");

    // The game installs; the launcher reads its log as it goes (a GUI executable has no
    // usable stdout) and keeps names.toml current for older launchers.
    public async Task<ContentEvent.Finished> InstallAsync(string version, string? disc2Folder, string? dlcFolder,
        IProgress<ContentEvent> progress, CancellationToken cancellation)
    {
        Directory.CreateDirectory(layout.ContentInstallUser);
        ProfileStore.EnsureContentLink(platform, Path.Combine(layout.ContentInstallUser, ProfileStore.ContentFolderName),
            layout.Content);
        RememberNames(disc2Folder);
        if (dlcFolder is not null) PrepareDlc(dlcFolder);
        Directory.CreateDirectory(layout.Logs);
        var log = Path.Combine(layout.Logs, "content-install.log");
        if (File.Exists(log)) File.Delete(log);
        var start = new ProcessStartInfo(layout.GameExecutable(version)) { UseShellExecute = false,
            WorkingDirectory = layout.BuildFolder(version) };
        foreach (var argument in LaunchArguments.ForContentInstall(layout, disc2Folder, dlcFolder, log))
            start.ArgumentList.Add(argument);
        using var process = Process.Start(start)!;
        return await FollowAsync(process, log, progress, cancellation);
    }

    // Cancelling stops the game too: it would go on writing into content\ and reading the
    // staging folder the caller deletes next.
    internal static async Task<ContentEvent.Finished> FollowAsync(Process process, string log, IProgress<ContentEvent> progress,
        CancellationToken cancellation)
    {
        try
        {
            return await ReadLogAsync(process, log, progress, cancellation);
        }
        catch (OperationCanceledException)
        {
            if (!process.HasExited) process.Kill(entireProcessTree: true);
            await process.WaitForExitAsync(CancellationToken.None);
            throw;
        }
    }

    private static async Task<ContentEvent.Finished> ReadLogAsync(Process process, string log, IProgress<ContentEvent> progress,
        CancellationToken cancellation)
    {
        var linesSeen = 0;
        ContentEvent.Finished? finished = null;
        while (true)
        {
            var exited = process.HasExited;
            if (File.Exists(log))
            {
                string[] lines;
                await using (var stream = new FileStream(log, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete))
                using (var reader = new StreamReader(stream))
                    lines = (await reader.ReadToEndAsync(cancellation)).Split('\n');
                foreach (var line in lines.Skip(linesSeen).Take(Math.Max(0, lines.Length - 1 - linesSeen)))
                {
                    if (ContentLog.Parse(line) is not { } e) continue;
                    progress.Report(e);
                    if (e is ContentEvent.Finished f) finished = f;
                }
                linesSeen = Math.Max(linesSeen, lines.Length - 1);
            }
            if (exited) break;
            await Task.Delay(250, cancellation);
        }
        return finished ?? throw new InvalidOperationException(
            $"The game stopped before it finished installing. See {log}.");
    }

    public IReadOnlyList<InstalledPackage> Installed()
    {
        if (!Directory.Exists(HeadersFolder)) return [];
        var packages = new List<InstalledPackage>();
        foreach (var header in Directory.EnumerateFiles(HeadersFolder, "*.header"))
        {
            var id = Path.GetFileNameWithoutExtension(header);
            if (IsDisc2(id) || !IsPackageName(id) ||
                ContentHeader.ReadMarketplace(header) is not { } entry || entry.FileName != id) continue;
            // A regenerated header may hold only the ID. The lossy cache key can name a different pack.
            var name = entry.DisplayName.Length == 0 ? id : entry.DisplayName;
            packages.Add(new InstalledPackage(id, name, !Directory.Exists(Path.Combine(PackagesFolder, id))));
        }
        return packages.OrderBy(p => p.DisplayName, StringComparer.CurrentCultureIgnoreCase).ToList();
    }

    private static bool IsPackageName(string id) =>
        id is not ("" or "." or "..") && id.IndexOfAny(Path.GetInvalidFileNameChars()) < 0 &&
        (!OperatingSystem.IsWindows() || !id.EndsWith('.') && !id.EndsWith(' '));

    // These are the four fixed filenames in disc2_install.cpp, even without a readable manifest.
    private static bool IsDisc2(string id) =>
        id.Length == 16 && id.StartsWith("4d5309100000000", StringComparison.OrdinalIgnoreCase) && id[^1] is >= '1' and <= '4';

    public void RemoveDlc(InstalledPackage package)
    {
        if (setup.Game == ProfileStore.Pfp4 || !Installed().Contains(package))
            throw new InvalidOperationException("The DLC list changed. Check the pack and try again.");

        var id = package.FileName;
        var folder = Path.Combine(PackagesFolder, id);
        var header = Path.Combine(HeadersFolder, id + ".header");
        var title = Path.Combine(layout.Content, "4D530910");
        foreach (var path in new[] { layout.Content, title, Path.Combine(title, "Headers"), HeadersFolder,
                                      PackagesFolder, folder, header, NamesFile, NamesFile + ".tmp" })
            CheckPath(path);
        if (Path.Exists(Path.Combine(HeadersFolder, id + ".installing")))
            throw new InvalidOperationException("This pack has an unfinished install. Its files were left in place.");
        if (package.FilesMissing)
        {
            if (Attributes(folder) is not null)
                throw new InvalidOperationException("The pack is no longer missing. Check the DLC list again.");
        }
        else
        {
            // Windows can resolve a different pack through its generated short name.
            if (!Directory.EnumerateDirectories(PackagesFolder).Any(d => Path.GetFileName(d) == id))
                throw new InvalidOperationException("The folder name does not match this pack.");
            CheckTree(folder);
            Directory.Delete(folder, recursive: true);
        }
        File.Delete(header);

        var key = Key(id);
        if (Directory.EnumerateFiles(HeadersFolder, "*.header").Any(h => Key(Path.GetFileNameWithoutExtension(h)) == key)) return;
        var names = Settings.TomlFile.Load(NamesFile);
        if (names.Get(key) is null) return;
        names.Remove(key);
        names.Save(NamesFile);
    }

    private static FileAttributes? Attributes(string path)
    {
        try { return File.GetAttributes(path); }
        catch (FileNotFoundException) { return null; }
        catch (DirectoryNotFoundException) { return null; }
    }

    private static void CheckPath(string path)
    {
        var attributes = Attributes(path);
        if (attributes?.HasFlag(FileAttributes.ReparsePoint) == true)
            throw new InvalidOperationException($"Cannot remove DLC through a link: {path}");
        if (attributes is { } flags && (OperatingSystem.IsLinux() ||
            OperatingSystem.IsMacOS() && flags.HasFlag(FileAttributes.Directory)) && UnixMount.IsMountPoint(path))
            throw new InvalidOperationException($"Cannot remove DLC through a mount point: {path}");
        if (OperatingSystem.IsWindows() && attributes?.HasFlag(FileAttributes.ReadOnly) == true &&
            !attributes.Value.HasFlag(FileAttributes.Directory))
            throw new InvalidOperationException($"Cannot remove a read-only file: {path}");
    }

    private static void CheckTree(string folder)
    {
        foreach (var child in Directory.EnumerateFileSystemEntries(folder))
        {
            CheckPath(child);
            if (Directory.Exists(child)) CheckTree(child);
        }
    }

    internal void PrepareDlc(string folder)
    {
        if (setup.Game == ProfileStore.Pfp4)
            throw new InvalidOperationException("Project Forza Plus 4 manages its own DLC.");
        // The game skips any package with a header, even after its files were deleted manually.
        var missing = Installed().Where(p => p.FilesMissing).ToDictionary(p => p.FileName);
        foreach (var (path, header) in DiscInput.EnumeratePackages(folder))
        {
            if (missing.Count == 0) break;
            var id = Path.GetFileName(path);
            if (!header.IsFm4Dlc || !IsPackageName(id) || IsDisc2(id)) continue;

            // Let the destination volume resolve case and Unicode variants, then verify the stored ID.
            var candidate = Path.Combine(HeadersFolder, id + ".header");
            if (!File.Exists(candidate) || ContentHeader.ReadMarketplace(candidate) is not { } entry ||
                !missing.TryGetValue(entry.FileName, out var match)) continue;
            // Another header with the same stored ID makes an alternate spelling ambiguous.
            if (id != entry.FileName && Directory.EnumerateFiles(HeadersFolder).Any(h =>
                h.EndsWith(".header", StringComparison.OrdinalIgnoreCase) &&
                Path.GetFileNameWithoutExtension(h) != entry.FileName &&
                ContentHeader.ReadMarketplace(h)?.FileName == entry.FileName)) continue;
            RemoveDlc(match);
            missing.Remove(match.FileName);
        }
        RememberNames(folder);
    }

    private void RememberNames(string? folder)
    {
        if (folder is null || !Directory.Exists(folder)) return;
        var names = Settings.TomlFile.Load(NamesFile);
        foreach (var (path, header) in DiscInput.EnumeratePackages(folder))
            if (header.DisplayName.Length > 0) names.Set(Key(Path.GetFileName(path)), header.DisplayName, quoted: true);
        Directory.CreateDirectory(layout.Content);
        names.Save(NamesFile);
    }

    // TOML keys allow letters, digits and underscores only.
    internal static string Key(string fileName) =>
        "p_" + new string(fileName.Select(c => char.IsAsciiLetterOrDigit(c) ? char.ToLowerInvariant(c) : '_').ToArray());
}
