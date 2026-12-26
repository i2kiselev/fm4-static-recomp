// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
using System.Diagnostics;
using Fm4StaticRecomp.Launcher.Core.Content;
using Fm4StaticRecomp.Launcher.Core.Discs;
using Fm4StaticRecomp.Launcher.Core.Install;
using Fm4StaticRecomp.Launcher.Core.Platform;
using Fm4StaticRecomp.Launcher.Core.Setup;
using Fm4StaticRecomp.Launcher.Tests.Discs;

namespace Fm4StaticRecomp.Launcher.Tests.Content;

public class ContentInstallerTests
{
    private const string Packages = "content/4D530910/00000002";
    private const string Headers = "content/4D530910/Headers/00000002";

    private static string AddHeader(TempDir temp, string id, string name = "Test Pack") =>
        temp.File($"{Headers}/{id}.header", ContentHeader.Build(ContentHeader.Marketplace, name, id, uint.MaxValue));

    [Fact]
    public void Lists_only_DLC_and_preserves_Disc_2_even_without_a_manifest()
    {
        using var temp = new TempDir();
        var installer = new ContentInstaller(new InstallLayout(temp.Path), Platforms.Current, new SetupState());
        foreach (var n in "1234") AddHeader(temp, "4D5309100000000" + n);
        AddHeader(temp, "first");
        temp.File($"{Packages}/first/car", [1]);
        Assert.Equal("first", Assert.Single(installer.Installed()).FileName);
    }

    [Fact]
    public void Removes_only_the_selected_package_and_its_unique_cached_name()
    {
        using var temp = new TempDir();
        var layout = new InstallLayout(temp.Path);
        var installer = new ContentInstaller(layout, Platforms.Current, new SetupState());
        var header = AddHeader(temp, "first");
        var car = temp.File($"{Packages}/first/Media/car", [1]);
        var keep = AddHeader(temp, "second");
        var other = temp.File($"{Packages}/second/car", [2]);
        var save = temp.File("profiles/main/user/save", [3]);
        var names = temp.File("content/names.toml", "p_first = \"Test Pack\"\np_second = \"Test Pack\"\n"u8.ToArray());

        var selected = installer.Installed().Single(p => p.FileName == "first");
        Assert.False(selected.FilesMissing);
        installer.RemoveDlc(selected);

        Assert.False(File.Exists(header));
        Assert.False(File.Exists(car));
        Assert.False(Directory.Exists(Path.Combine(layout.Root, Packages, "first")));
        Assert.True(File.Exists(keep));
        Assert.Equal(2, File.ReadAllBytes(other).Single());
        Assert.Equal(3, File.ReadAllBytes(save).Single());
        Assert.Equal("p_second = \"Test Pack\"\n", File.ReadAllText(names));
        Assert.Equal("second", Assert.Single(new ContentInstaller(layout, Platforms.Current, new SetupState()).Installed()).FileName);
    }

    [Fact]
    public void Clear_rechecks_missing_files_and_keeps_a_shared_name_key()
    {
        using var temp = new TempDir();
        var installer = new ContentInstaller(new InstallLayout(temp.Path), Platforms.Current, new SetupState());
        var header = AddHeader(temp, "x-y", "Missing");
        AddHeader(temp, "x_y", "Present");
        temp.File($"{Packages}/x_y/car", [1]);
        var names = temp.File("content/names.toml", "p_x_y = \"Present\"\n"u8.ToArray());
        var stale = installer.Installed().Single(p => p.FilesMissing);
        Assert.Equal("Missing", stale.DisplayName);
        var restored = temp.File($"{Packages}/x-y/car", [2]);
        Assert.Throws<InvalidOperationException>(() => installer.RemoveDlc(stale));
        Assert.True(File.Exists(restored));
        Directory.Move(Path.GetDirectoryName(restored)!, Path.Combine(temp.Path, "restored"));
        installer.RemoveDlc(stale);
        Assert.False(File.Exists(header));
        Assert.Equal("p_x_y = \"Present\"\n", File.ReadAllText(names));
    }

    [Fact]
    public void Reinstall_clears_only_the_matching_missing_DLC_before_the_game_checks_headers()
    {
        using var temp = new TempDir();
        var installer = new ContentInstaller(new InstallLayout(temp.Path), Platforms.Current, new SetupState());
        var stale = AddHeader(temp, "missing");
        var other = AddHeader(temp, "other");
        var ok = AddHeader(temp, "ok");
        var disc = AddHeader(temp, "4d53091000000001");
        temp.File($"{Packages}/ok/car", [1]);
        foreach (var id in new[] { "missing", "ok", "4d53091000000001" })
            temp.File($"input/{id}", GodBuilder.Header("LIVE", 2, PackageHeader.Fm4TitleId, 0, "New name"));
        temp.File("input/other", [1]);
        installer.PrepareDlc(Path.Combine(temp.Path, "input"));
        Assert.False(File.Exists(stale));
        Assert.True(File.Exists(other));
        Assert.True(File.Exists(ok));
        Assert.True(File.Exists(disc));
        AddHeader(temp, "missing", "New name");
        temp.File($"{Packages}/missing/car", [3]);
        Assert.Contains(installer.Installed(), p => !p.FilesMissing && p.DisplayName == "New name");
    }

    [Fact]
    public void Protects_mod_content_foreign_headers_and_unfinished_installs()
    {
        using var temp = new TempDir();
        var setup = new SetupState();
        var installer = new ContentInstaller(new InstallLayout(temp.Path), Platforms.Current, setup);
        var header = AddHeader(temp, "pack");
        var selected = Assert.Single(installer.Installed());
        setup.Game = "pfp4";
        Assert.Throws<InvalidOperationException>(() => installer.RemoveDlc(selected));
        temp.File("input/pack", GodBuilder.Header("LIVE", 2, PackageHeader.Fm4TitleId, 0, "Pack"));
        Assert.Throws<InvalidOperationException>(() => installer.PrepareDlc(Path.Combine(temp.Path, "input")));
        setup.Game = null;
        File.WriteAllBytes(header, ContentHeader.Build(ContentHeader.Marketplace, "Test Pack", "else", null));
        Assert.Throws<InvalidOperationException>(() => installer.RemoveDlc(selected));
        File.WriteAllBytes(header, ContentHeader.Build(ContentHeader.SaveGame, "Test Pack", "pack", null));
        Assert.Throws<InvalidOperationException>(() => installer.RemoveDlc(selected));
        AddHeader(temp, "pack");
        temp.File($"{Headers}/pack.installing", []);
        Assert.Throws<InvalidOperationException>(() => installer.RemoveDlc(selected));
        Assert.True(File.Exists(header));
    }

    [Theory]
    [InlineData("pack")]
    [InlineData("pack/Media")]
    [InlineData("")]
    public void Refuses_links_in_the_package_tree(string child)
    {
        using var temp = new TempDir();
        var installer = new ContentInstaller(new InstallLayout(temp.Path), Platforms.Current, new SetupState());
        var header = AddHeader(temp, "pack");
        var folder = Path.Combine(temp.Path, Packages);
        Directory.CreateDirectory(Path.Combine(folder, "pack", "Media"));
        var selected = Assert.Single(installer.Installed());
        var target = Path.Combine(temp.Path, "target");
        var link = Path.TrimEndingDirectorySeparator(Path.Combine(folder, child));
        Directory.Move(link, target);
        Platforms.Current.CreateDirectoryLink(link, target);
        try
        {
            Assert.Throws<InvalidOperationException>(() => installer.RemoveDlc(selected));
            Assert.True(File.Exists(header));
            Assert.True(Directory.Exists(target));
        }
        finally { Directory.Delete(link); }
    }

    [Fact]
    public void Ignores_unsafe_header_names_and_rejects_an_unlisted_target()
    {
        using var temp = new TempDir();
        var installer = new ContentInstaller(new InstallLayout(temp.Path), Platforms.Current, new SetupState());
        AddHeader(temp, "..");
        AddHeader(temp, ".");
        if (OperatingSystem.IsWindows()) AddHeader(temp, "alias.");
        var file = temp.File($"{Packages}/pack/car", [2]);
        Assert.Empty(installer.Installed());
        Assert.Throws<InvalidOperationException>(() => installer.RemoveDlc(new InstalledPackage("pack", "Test Pack", false)));
        Assert.True(File.Exists(file));
    }

    [Fact]
    public void Refuses_to_delete_a_windows_short_name_alias_of_another_pack()
    {
        if (!OperatingSystem.IsWindows()) return;
        using var temp = new TempDir();
        var installer = new ContentInstaller(new InstallLayout(temp.Path), Platforms.Current, new SetupState());
        var file = temp.File($"{Packages}/LargePackageFolder/car", [1]);
        var header = AddHeader(temp, "LARGEP~1");
        var package = Assert.Single(installer.Installed());
        if (!package.FilesMissing)
            Assert.Throws<InvalidOperationException>(() => installer.RemoveDlc(package));
        Assert.True(File.Exists(file));
        Assert.True(File.Exists(header));
    }

    [Fact]
    public void Lists_removes_and_reinstalls_a_pack_with_a_UTF8_filename()
    {
        using var temp = new TempDir();
        var installer = new ContentInstaller(new InstallLayout(temp.Path), Platforms.Current, new SetupState());
        const string id = "Café";
        var header = ContentHeader.Build(ContentHeader.Marketplace, "Test Pack", id, uint.MaxValue);
        "Café"u8.CopyTo(header.AsSpan(0x108));
        var path = temp.File($"{Headers}/{id}.header", header);
        var car = temp.File($"{Packages}/{id}/car", [1]);
        var pack = Assert.Single(installer.Installed());
        Assert.Equal(id, pack.FileName);
        installer.RemoveDlc(pack);
        Assert.False(File.Exists(car));
        Assert.False(File.Exists(path));

        File.WriteAllBytes(path, header);
        temp.File($"input/{id}", GodBuilder.Header("LIVE", 2, PackageHeader.Fm4TitleId, 0, "Test Pack"));
        installer.PrepareDlc(Path.Combine(temp.Path, "input"));
        Assert.False(File.Exists(path));
    }

    [Fact]
    public void Regenerated_header_never_borrows_a_different_packs_cached_name()
    {
        using var temp = new TempDir();
        var installer = new ContentInstaller(new InstallLayout(temp.Path), Platforms.Current, new SetupState());
        AddHeader(temp, "x-y", "x-y");
        AddHeader(temp, "x_y", "July");
        temp.File("content/names.toml", "p_x_y = \"July\"\n"u8.ToArray());
        var packs = installer.Installed();
        installer.RemoveDlc(packs.Single(p => p.FileName == "x_y"));
        Assert.Equal("x-y", Assert.Single(installer.Installed()).DisplayName);
        Assert.Equal("x-y", packs.Single(p => p.FileName == "x-y").DisplayName);
    }

    [Theory]
    [InlineData("second")]
    [InlineData("SECOND")]
    public void Reinstall_does_not_clear_a_different_packs_header_when_metadata_is_copied(string input)
    {
        using var temp = new TempDir();
        var installer = new ContentInstaller(new InstallLayout(temp.Path), Platforms.Current, new SetupState());
        var original = AddHeader(temp, "first");
        var copy = temp.File($"{Headers}/second.header", File.ReadAllBytes(original));
        temp.File($"input/{input}", GodBuilder.Header("LIVE", 2, PackageHeader.Fm4TitleId, 0, "Test Pack"));
        installer.PrepareDlc(Path.Combine(temp.Path, "input"));
        Assert.True(File.Exists(original));
        Assert.True(File.Exists(copy));
    }

    [Fact]
    public void Reinstall_ignores_an_intact_read_only_pack_alongside_a_missing_one()
    {
        if (!OperatingSystem.IsWindows()) return;
        using var temp = new TempDir();
        var installer = new ContentInstaller(new InstallLayout(temp.Path), Platforms.Current, new SetupState());
        AddHeader(temp, "other");
        var header = AddHeader(temp, "intact");
        temp.File($"{Packages}/intact/car", [1]);
        temp.File("input/intact", GodBuilder.Header("LIVE", 2, PackageHeader.Fm4TitleId, 0, "Test Pack"));
        File.SetAttributes(header, FileAttributes.ReadOnly);
        try
        {
            installer.PrepareDlc(Path.Combine(temp.Path, "input"));
            Assert.True(File.Exists(header));
        }
        finally { File.SetAttributes(header, FileAttributes.Normal); }
    }

    [Theory]
    [InlineData("Pack", "pack")]
    [InlineData("Café", "Cafe\u0301")]
    public void Reinstall_follows_the_destination_volumes_header_lookup(string id, string input)
    {
        using var temp = new TempDir();
        var installer = new ContentInstaller(new InstallLayout(temp.Path), Platforms.Current, new SetupState());
        var bytes = ContentHeader.Build(ContentHeader.Marketplace, "Test Pack", "", uint.MaxValue);
        System.Text.Encoding.UTF8.GetBytes(id).CopyTo(bytes, 0x108);
        var original = temp.File($"{Headers}/{id}.header", bytes);
        temp.File($"input/{input}", GodBuilder.Header("LIVE", 2, PackageHeader.Fm4TitleId, 0, "Test Pack"));
        var same = File.Exists(Path.Combine(temp.Path, Headers, input + ".header"));

        installer.PrepareDlc(Path.Combine(temp.Path, "input"));

        Assert.Equal(!same, File.Exists(original));
    }

    [Theory]
    [InlineData("Pack.")]
    [InlineData("Pack ")]
    [InlineData("Pack?")]
    [InlineData("Pack:A")]
    [InlineData("Pack\\A")]
    public void Unix_package_names_survive_listing_removal_and_reinstall(string id)
    {
        if (OperatingSystem.IsWindows()) return;
        using var temp = new TempDir();
        var installer = new ContentInstaller(new InstallLayout(temp.Path), Platforms.Current, new SetupState());
        var headers = Directory.CreateDirectory(Path.Combine(temp.Path, Headers));
        var header = Path.Combine(headers.FullName, id + ".header");
        var data = ContentHeader.Build(ContentHeader.Marketplace, "Test Pack", id, uint.MaxValue);
        File.WriteAllBytes(header, data);
        var folder = Directory.CreateDirectory(Path.Combine(temp.Path, Packages, id));
        File.WriteAllText(Path.Combine(folder.FullName, "car"), "test");

        installer.RemoveDlc(Assert.Single(installer.Installed()));
        Assert.False(Directory.Exists(folder.FullName));
        Assert.False(File.Exists(header));

        File.WriteAllBytes(header, data);
        var input = Directory.CreateDirectory(Path.Combine(temp.Path, "input"));
        File.WriteAllBytes(Path.Combine(input.FullName, id), GodBuilder.Header("LIVE", 2, PackageHeader.Fm4TitleId, 0, "Test Pack"));
        installer.PrepareDlc(input.FullName);
        Assert.False(File.Exists(header));
    }

    [Fact]
    public void Unix_mount_probe_distinguishes_the_root_and_a_regular_folder()
    {
        if (OperatingSystem.IsWindows()) return;
        using var temp = new TempDir();
        Assert.True(UnixMount.IsMountPoint("/"));
        Assert.False(UnixMount.IsMountPoint(temp.Path));
        if (OperatingSystem.IsLinux()) Assert.True(UnixMount.IsMountPoint("/proc"));
    }

    private static Process Sleeper(string seconds)
    {
        var start = new ProcessStartInfo(PowerShell.Executable()) { UseShellExecute = false, CreateNoWindow = true };
        foreach (var argument in new[] { "-NoLogo", "-NoProfile", "-Command", $"Start-Sleep -Seconds {seconds}" })
            start.ArgumentList.Add(argument);
        return Process.Start(start)!;
    }

    [Fact]
    public async Task Cancelling_stops_the_game()
    {
        if (!OperatingSystem.IsWindows()) return;
        using var temp = new TempDir();
        using var process = Sleeper("60");
        using var cancel = new CancellationTokenSource(TimeSpan.FromMilliseconds(500));
        var clock = Stopwatch.StartNew();
        await Assert.ThrowsAnyAsync<OperationCanceledException>(() => ContentInstaller.FollowAsync(process,
            Path.Combine(temp.Path, "content-install.log"), new SyncProgress<ContentEvent>(_ => { }), cancel.Token));
        Assert.True(clock.Elapsed < TimeSpan.FromSeconds(10), clock.Elapsed.ToString());
        Assert.True(process.HasExited);
    }

    [Fact]
    public async Task Reports_the_log_s_lines_until_the_game_exits()
    {
        if (!OperatingSystem.IsWindows()) return;
        using var temp = new TempDir();
        var log = temp.File("content-install.log",
            "[info] Content: installed 4d53091000000001\n[info] Content: install finished, 1 installed, 0 skipped, 0 failed\n"u8.ToArray());
        using var process = Sleeper("0");
        var events = new List<ContentEvent>();
        var finished = await ContentInstaller.FollowAsync(process, log, new SyncProgress<ContentEvent>(events.Add), CancellationToken.None);
        Assert.Equal(new ContentEvent.Finished(1, 0, 0), finished);
        Assert.Equal(2, events.Count);
    }
}
