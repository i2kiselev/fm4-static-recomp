// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
using System.Text.Json;
using Fm4StaticRecomp.Launcher.Core.Install;
using Fm4StaticRecomp.Launcher.Core.Profiles;
using Fm4StaticRecomp.Launcher.Core.Settings;

namespace Fm4StaticRecomp.Launcher.Tests.Install;

public class RecompLauncherTests
{
    private static JsonElement Manifest() =>
        JsonSerializer.Deserialize<JsonElement>(File.ReadAllText(Path.Combine(AppContext.BaseDirectory, "../../../../../recomplauncher.json")));

    [Fact]
    public void Play_keeps_interactive_setup_and_uses_the_active_profile_once_ready()
    {
        var manifest = Manifest();
        Assert.False(manifest.TryGetProperty("inputs", out _));
        Assert.False(manifest.TryGetProperty("prepare", out _));
        var request = SkipLauncherRequest.Parse(manifest.GetProperty("start").GetProperty("args").Deserialize<string[]>()!);
        Assert.NotNull(request);
        Assert.Null(request.Decide(StartKind.Setup, [], null).Profile);
        Profile[] profiles = [new("a", "a", "First", "First", null), new("b", "b", "Second", "Second", null)];
        Assert.Same(profiles[1], request.Decide(StartKind.Ready, profiles, "b").Profile);
    }

    [Fact]
    public void Settings_write_the_portable_install_files_read_by_FM4()
    {
        using var temp = new TempDir();
        var layout = InstallLayout.ForLauncher(temp.Path);
        var manifest = Manifest();
        var files = manifest.GetProperty("config").EnumerateArray().ToDictionary(
            c => c.GetProperty("id").GetString()!,
            c => c.GetProperty("file")[0].GetProperty("path").GetString()!.Replace("{install}", temp.Path));
        Directory.CreateDirectory(layout.Config);
        foreach (var setting in manifest.GetProperty("settings").EnumerateArray())
        {
            var path = files[setting.GetProperty("in").GetString()!];
            if (setting.TryGetProperty("slider", out var slider))
            {
                File.AppendAllText(path, $"{slider.GetProperty("key").GetString()} = {slider.GetProperty("max")}\n");
                continue;
            }
            var choices = setting.GetProperty("choices");
            var index = setting.GetProperty("id").GetString() == "vibration" ? 0 : choices.GetArrayLength() - 1;
            var value = choices[index].GetProperty("set").EnumerateObject().Single();
            File.AppendAllText(path, $"{value.Name} = {value.Value.GetString()}\n");
        }

        var launcher = LauncherSettings.Load(layout.LauncherToml);
        Assert.True(launcher.Windowed);
        Assert.True(launcher.ShowFps);
        Assert.True(launcher.SkipTitleScreen);
        Assert.False(launcher.ControllerVibration);
        Assert.Equal("nl", launcher.Language);
        var graphics = TomlFile.Load(layout.GraphicsToml);
        Assert.Equal("240", graphics.Get("fm4_frame_rate"));
        Assert.Equal("4", graphics.Get("resolution_scale"));
        Assert.Equal("32:9", graphics.Get(WindowSizes.RatioKey));
    }
}
