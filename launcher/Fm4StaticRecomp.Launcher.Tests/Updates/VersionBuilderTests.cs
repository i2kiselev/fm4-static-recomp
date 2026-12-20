// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
using System.IO.Compression;
using System.Security.Cryptography;
using Fm4StaticRecomp.Launcher.Core.Install;
using Fm4StaticRecomp.Launcher.Core.Platform;
using Fm4StaticRecomp.Launcher.Core.Profiles;
using Fm4StaticRecomp.Launcher.Core.Settings;
using Fm4StaticRecomp.Launcher.Core.Setup;
using Fm4StaticRecomp.Launcher.Core.Updates;

namespace Fm4StaticRecomp.Launcher.Tests.Updates;

public class VersionBuilderTests
{
    static string SetupScript => OperatingSystem.IsMacOS() ? Path.Combine("tools", "setup-macos.py")
        : OperatingSystem.IsLinux() ? Path.Combine("linux", "setup-linux.py") : Path.Combine("tools", "setup.ps1");

    private sealed class FakeRunner(Func<SetupRequest, int, SetupFailure?> result) : IBuildRunner
    {
        public int Calls { get; private set; }

        public Task<SetupFailure?> BuildAsync(SetupRequest request, IProgress<SetupEvent> progress, Action<string> logLine,
            CancellationToken cancellation) => Task.FromResult(result(request, ++Calls));
    }

    private static FakeRunner Successful(InstallLayout layout) => new((request, _) =>
    {
        Directory.CreateDirectory(layout.BuildFolder(request.Version));
        File.WriteAllBytes(layout.GameExecutable(request.Version), [1]);
        return null;
    });

    private static SetupFailure Fail => new("boom", "build", 1, [], null, null, "");

    private static SetupRequest Request(string version) => new(version, 0, true, false);

    private static string Zip(TempDir temp, string name, bool withSetup = true)
    {
        var folder = Path.Combine(temp.Path, name);
        Directory.CreateDirectory(Path.Combine(folder, "tools"));
        Directory.CreateDirectory(Path.Combine(folder, "linux"));
        if (withSetup) File.WriteAllText(Path.Combine(folder, SetupScript), name);
        else File.WriteAllText(Path.Combine(folder, "tools", "other.ps1"), name);
        ZipFile.CreateFromDirectory(folder, folder + ".zip");
        return folder + ".zip";
    }

    private static (InstallLayout, LauncherSettings, SetupState, VersionStore) Make(TempDir temp)
    {
        var layout = new InstallLayout(Path.Combine(temp.Path, "install"));
        Directory.CreateDirectory(layout.Root);
        var settings = LauncherSettings.Load(layout.LauncherToml);
        return (layout, settings, SetupState.Load(layout.SetupState), new VersionStore(layout, settings));
    }

    [Fact]
    public async Task Preview_rebuild_preserves_the_installed_game_and_retries_until_success()
    {
        using var temp = new TempDir();
        var (layout, settings, state, versions) = Make(temp);
        const string version = "0.4.0";
        state.Disc1Release = "1.0 USA";
        state.Disc2Installed = true;
        state.BuiltVersions.Add(version);
        state.Save();
        settings.ActiveProfile = "main";
        versions.Activate(version);
        var legacyHash = await versions.ExtractPayloadAsync(Zip(temp, "legacy"), version, default);
        Directory.CreateDirectory(layout.BuildFolder(version));
        File.WriteAllText(layout.GameExecutable(version), "old");
        Assert.False(versions.IsBuilt(version, legacyHash, state));

        var zip = Zip(temp, "preview");
        var hash = Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(zip)));
        var key = versions.ResolveBuild(version, hash, state);
        Assert.NotEqual(version, key);
        Assert.Equal(version, Version.Parse(key).ToString(3));
        Assert.True(WheelSettings.Supports(key));
        Assert.True(ControlsSettings.Supports(key));
        var request = Request(key) with { CompatibleUpdate = true };
        Assert.Contains(layout.SetupScript(key), SetupRunner.Arguments(layout, request));
        Assert.Contains(layout.Cache(key), SetupRunner.Arguments(layout, request));
        var progress = new SyncProgress<SetupEvent>(_ => { });
        var runner = new FakeRunner((attempt, call) =>
        {
            Assert.True(attempt.CompatibleUpdate);
            Directory.CreateDirectory(layout.BuildFolder(key));
            File.WriteAllText(layout.GameExecutable(key), "candidate");
            if (call == 1) return Fail;
            if (call == 2) throw new OperationCanceledException();
            return null;
        });
        var builder = new VersionBuilder(layout, versions, state, runner);
        await Assert.ThrowsAsync<InvalidDataException>(() =>
            builder.BuildVersionAsync(request, zip, progress, _ => { }, default, legacyHash));
        Assert.False(Directory.Exists(layout.Source(key)));
        Assert.NotNull(await builder.BuildVersionAsync(request, zip, progress, _ => { }, default, hash));
        Assert.Equal(key, versions.ResolveBuild(version, hash, state));
        Assert.Equal(StartKind.BuildVersion, StartDecision.Decide(state, 1, versions.IsBuilt(key, hash, state)));
        await Assert.ThrowsAsync<OperationCanceledException>(() =>
            builder.BuildVersionAsync(request, zip, progress, _ => { }, default));
        Assert.False(versions.IsBuilt(key, hash, state));
        Assert.Equal(version, LauncherSettings.Load(layout.LauncherToml).ActiveVersion);
        Assert.Equal("legacy", File.ReadAllText(layout.SetupScript(version)));
        Assert.Equal("old", File.ReadAllText(layout.GameExecutable(version)));
        Assert.Null(await builder.BuildVersionAsync(request, zip, progress, _ => { }, default));

        settings = LauncherSettings.Load(layout.LauncherToml);
        state = SetupState.Load(layout.SetupState);
        versions = new VersionStore(layout, settings);
        Assert.Equal(key, versions.Active);
        Assert.Equal("main", settings.ActiveProfile);
        Assert.True(state.Disc2Installed);
        Assert.Equal(key, versions.ResolveBuild(version, hash, state));
        Assert.True(versions.IsBuilt(key, hash, state));
        Assert.NotEqual(key, versions.ResolveBuild(version, legacyHash, state));
        versions.GoBack();
        Assert.Equal(version, versions.Active);
        Assert.Equal(key, versions.ResolveBuild(version, hash, state));
        Assert.Equal(StartKind.Ready, StartDecision.Decide(state, 1, versions.IsBuilt(key, hash, state)));
        Assert.Equal(version, versions.Active);
        File.Delete(layout.GameExecutable(key));
        Assert.False(versions.IsBuilt(key, hash, state));
        Assert.NotEqual(key, versions.ResolveBuild(version, hash, state));
    }

    [Fact]
    public async Task A_dormant_profile_gets_a_backup_after_its_build_was_pruned()
    {
        using var temp = new TempDir();
        var (layout, settings, state, versions) = Make(temp);
        var runner = Successful(layout);
        var builder = new VersionBuilder(layout, versions, state, runner);
        var keys = new List<string>();
        var profiles = new ProfileStore(layout, Platforms.Current, "vanilla");
        var profile = profiles.Create("Dormant");
        temp.File(Path.Combine("install", "profiles", profile.Id, "user", "B13EBABEBABEBABE", "save.bin"), [1]);
        foreach (var name in new[] { "preview1", "preview2", "preview3", "stable" })
        {
            var zip = Zip(temp, name);
            var hash = Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(zip)));
            var key = versions.ResolveBuild("0.4.0", hash, state);
            Assert.False(versions.IsBuilt(key, hash, state));
            Assert.Null(await builder.BuildVersionAsync(Request(key), zip, new SyncProgress<SetupEvent>(_ => { }),
                _ => { }, default, hash));
            Assert.Equal(key, versions.ResolveBuild("0.4.0", hash, state));
            Assert.True(versions.IsBuilt(key, hash, state));
            keys.Add(key);
            if (name is "preview1" or "stable")
                Assert.NotNull(PlayPreparation.BackupIfNeeded(profiles.Get(profile.Id), key, profiles, layout, Platforms.Current));
        }
        Assert.Equal(4, keys.Distinct().Count());
        Assert.Equal(keys[3], settings.ActiveVersion);
        Assert.Equal(keys[2], settings.PreviousVersion);
        Assert.False(Directory.Exists(layout.Source(keys[0])));
        Assert.Contains(keys[0], state.BuiltVersions);
        Assert.False(versions.IsBuilt(keys[0], new string('A', 64), state));
        versions.GoBack();
        Assert.Equal("preview3", File.ReadAllText(layout.SetupScript(versions.Active!)));
    }

    [Fact]
    public void A_pruned_suffix_collision_also_reserves_its_backup_identity()
    {
        using var temp = new TempDir();
        var (_, _, state, versions) = Make(temp);
        state.BuiltVersions = ["0.4.0", "0.4.0.1"];
        var hash = "0000001" + new string('A', 57);
        Assert.Equal("0.4.0.2", versions.ResolveBuild("0.4.0", hash, state));
    }

    [Fact]
    public async Task Reload_after_interrupted_activation_finishes_without_recompiling_or_undoing_rollback()
    {
        using var temp = new TempDir();
        var (layout, settings, state, versions) = Make(temp);
        var runner = Successful(layout);
        var progress = new SyncProgress<SetupEvent>(_ => { });
        var builder = new VersionBuilder(layout, versions, state, runner);
        Assert.Null(await builder.BuildVersionAsync(Request("0.4.0"), Zip(temp, "old"), progress, _ => { }, default));
        var oldSelection = File.ReadAllBytes(layout.LauncherToml);
        var zip = Zip(temp, "next");
        var hash = Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(zip)));
        var key = versions.ResolveBuild("0.4.0", hash, state);
        Assert.Null(await builder.BuildVersionAsync(Request(key), zip, progress, _ => { }, default, hash));
        File.WriteAllBytes(layout.LauncherToml, oldSelection);

        settings = LauncherSettings.Load(layout.LauncherToml);
        state = SetupState.Load(layout.SetupState);
        versions = new VersionStore(layout, settings);
        Assert.Equal("0.4.0", versions.Active);
        Assert.Equal(key, versions.ResolveBuild("0.4.0", hash, state));
        builder = new VersionBuilder(layout, versions, state, runner);
        Assert.Null(await builder.BuildVersionAsync(Request(key), zip, progress, _ => { }, default, hash));
        Assert.Equal(2, runner.Calls);
        Assert.Equal(key, LauncherSettings.Load(layout.LauncherToml).ActiveVersion);
        versions.GoBack();
        versions = new VersionStore(layout, LauncherSettings.Load(layout.LauncherToml));
        Assert.Equal(key, versions.ResolveBuild("0.4.0", hash, state));
        Assert.True(versions.IsBuilt(key, hash, state));
        Assert.Equal("0.4.0", versions.Active);
    }

    [Fact]
    public async Task A_successful_build_is_recorded_and_activated()
    {
        using var temp = new TempDir();
        var (layout, settings, state, versions) = Make(temp);
        var runner = Successful(layout);
        Assert.Null(await new VersionBuilder(layout, versions, state, runner).BuildVersionAsync(Request("0.1.0"), Zip(temp, "a"),
            new SyncProgress<SetupEvent>(_ => { }), _ => { }, CancellationToken.None));
        Assert.Contains("0.1.0", SetupState.Load(layout.SetupState).BuiltVersions);
        Assert.Equal("0.1.0", settings.ActiveVersion);
        Assert.Equal(1, runner.Calls);
    }

    [Fact]
    public async Task A_failed_update_keeps_the_old_version_active_and_untouched()
    {
        using var temp = new TempDir();
        var (layout, settings, state, versions) = Make(temp);
        await new VersionBuilder(layout, versions, state, Successful(layout)).BuildVersionAsync(Request("0.1.0"),
            Zip(temp, "a"), new SyncProgress<SetupEvent>(_ => { }), _ => { }, CancellationToken.None);
        var oldExe = layout.GameExecutable("0.1.0");
        var runner = new FakeRunner((_, _) => Fail);
        var failure = await new VersionBuilder(layout, versions, state, runner).BuildVersionAsync(Request("0.2.0"), Zip(temp, "b"),
            new SyncProgress<SetupEvent>(_ => { }), _ => { }, CancellationToken.None);
        Assert.NotNull(failure);
        Assert.Equal(1, runner.Calls);
        Assert.Equal("0.1.0", settings.ActiveVersion);
        Assert.Equal([1], File.ReadAllBytes(oldExe));
        Assert.DoesNotContain("0.2.0", SetupState.Load(layout.SetupState).BuiltVersions);
    }

    [Fact]
    public async Task A_missing_game_executable_prevents_activation()
    {
        using var temp = new TempDir();
        var (layout, settings, state, versions) = Make(temp);
        var builder = new VersionBuilder(layout, versions, state, new FakeRunner((_, _) => null));
        Assert.NotNull(await builder.BuildVersionAsync(Request("0.4.0"), Zip(temp, "a"),
            new SyncProgress<SetupEvent>(_ => { }), _ => { }, default));
        Assert.Null(settings.ActiveVersion);
        Assert.Empty(state.BuiltVersions);
    }

    [Fact]
    public async Task A_payload_without_setup_is_a_failure_and_runs_nothing()
    {
        using var temp = new TempDir();
        var (layout, settings, state, versions) = Make(temp);
        var runner = Successful(layout);
        var failure = await new VersionBuilder(layout, versions, state, runner).BuildVersionAsync(Request("0.1.0"),
            Zip(temp, "a", withSetup: false), new SyncProgress<SetupEvent>(_ => { }), _ => { }, CancellationToken.None);
        Assert.Contains(Path.GetFileName(SetupScript), failure!.Message);
        Assert.Equal(0, runner.Calls);
        Assert.Null(settings.ActiveVersion);
    }

    [Fact]
    public async Task An_old_version_that_cannot_be_deleted_does_not_undo_the_switch()
    {
        using var temp = new TempDir();
        var (layout, settings, state, versions) = Make(temp);
        var builder = new VersionBuilder(layout, versions, state, Successful(layout));
        var lines = new List<string>();
        foreach (var (version, zip) in new[] { ("0.1.0", "a"), ("0.2.0", "b") })
            await builder.BuildVersionAsync(Request(version), Zip(temp, zip), new SyncProgress<SetupEvent>(_ => { }), lines.Add,
                CancellationToken.None);
        // A virus scanner or Explorer holding a file of the version that goes.
        var held = temp.File(Path.Combine("install", "source", "0.1.0", "out", "held.o"), [1]);
        SetupFailure? failure;
        using (File.Open(held, FileMode.Open, FileAccess.Read, FileShare.None))
            failure = await builder.BuildVersionAsync(Request("0.3.0"), Zip(temp, "c"), new SyncProgress<SetupEvent>(_ => { }),
                lines.Add, CancellationToken.None);
        Assert.Null(failure);
        Assert.Equal("0.3.0", settings.ActiveVersion);
        if (OperatingSystem.IsWindows()) Assert.Contains(lines, l => l.Contains("0.1.0") && l.Contains("could not be deleted"));
    }
}
