// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
using System.Security.Cryptography;
using Fm4StaticRecomp.Launcher.Core.Profiles;
using Fm4StaticRecomp.Launcher.Core.Settings;

namespace Fm4StaticRecomp.Launcher.Tests.Settings;

public class ControllerLayoutTests
{
    private const ControlSet Driving = ControlSet.Driving;

    [Theory]
    [InlineData(0, "Handbrake", "Gear up", "Gear down", "Rewind", "Clutch", "Look straight back", "Brake", "Throttle")]
    [InlineData(1, "Gear down", "Handbrake", "Gear up", "Rewind", "Clutch", "Look straight back", "Brake", "Throttle")]
    [InlineData(2, "Gear down", "Gear up", "Handbrake", "Rewind", "Clutch", "Look straight back", "Brake", "Throttle")]
    [InlineData(3, "Handbrake", "Rewind", "Gear down", "Gear up", "Clutch", "Look straight back", "Brake", "Throttle")]
    [InlineData(4, "Handbrake", "Gear down", "Rewind", "Gear up", "Clutch", "Look straight back", "Brake", "Throttle")]
    [InlineData(5, "Clutch", "Handbrake", "Rewind", "Look straight back", "Gear down", "Gear up", "Brake", "Throttle")]
    [InlineData(6, "Look straight back", "Handbrake", "Rewind", "Clutch", "Gear down", "Gear up", "Brake", "Throttle")]
    [InlineData(7, "Throttle", "Handbrake", "Brake", "Rewind", "Clutch", "Look straight back", "Gear down", "Gear up")]
    [InlineData(8, "Throttle", "Brake", "Handbrake", "Rewind", "Gear down", "Gear up", "Clutch", "Look straight back")]
    [InlineData(9, "Look back", "Look right", "Look left", "Rewind", "Gear down", "Gear up", "Brake", "Throttle")]
    [InlineData(10, "Look back", "Look right", "Look left", "Rewind", "Clutch", "Handbrake", "Brake", "Throttle")]
    [InlineData(11, "Look back", "Look right", "Look left", "Rewind", "Gear down", "Gear up", "Clutch", "Handbrake")]
    [InlineData(12, "Handbrake", "Gear up", "Gear down", "Rewind", "Look straight back", "Clutch", "Throttle", "Brake")]
    public void Driving_rows_keep_their_Xbox_targets(int id, params string[] labels)
    {
        var rows = new ControllerLayout(id).Rows;
        Assert.Equal(ControlsCatalog.Rows(Driving).Select(r => (r.Id, r.Pad)), rows.Select(r => (r.Id, r.Pad)));
        ControlRow Row(string pad) => rows.Single(r => r.Pad == pad);
        Assert.Equal(labels, new[] { "A", "B", "X", "Y", "LB", "RB", "LT", "RT" }.Select(p => Row(p).Label));
        Assert.Equal(id is 9 or 10 or 11, Row("R-STICK LEFT").Other);
        Assert.Equal(id is 9 or 10 or 11, Row("R-STICK RIGHT").Other);
        Assert.Equal(id switch { 9 => "Clutch", 10 => "Gear down", 11 => "Throttle", _ => "Look forward" }, Row("R-STICK UP").Label);
        Assert.Equal(id switch { 9 => "Handbrake", 10 => "Gear up", 11 => "Brake", _ => "Look back" }, Row("R-STICK DOWN").Label);
        Assert.Equal("Pause", Row("START").Label);
        Assert.Equal("Camera", Row("BACK").Label);
    }

    [Theory]
    [InlineData("0 0", "Look straight back", "Rewind", "Camera")]
    [InlineData("1 0", "Camera", "Rewind", "Look straight back")]
    [InlineData("0 1", "Look straight back", "Camera", "Rewind")]
    [InlineData("1 1", "Camera", "Look straight back", "Rewind")]
    public void Switches_follow_actions_and_preserve_keyboard_telemetry(string flags, string rb, string y, string back)
    {
        using var temp = new TempDir();
        var profile = new Profile("one", temp.Path, "One", "One", null);
        Record(profile, $"7 1 1 1 {flags}");
        var rows = ControllerLayout.ForProfile(profile).Rows.ToDictionary(r => r.Id);
        Assert.Equal(rb, rows["right_shoulder"].Label);
        Assert.Equal(y, rows["y"].Label);
        Assert.Equal(back, rows["back"].Label);
        Assert.Equal("Gear down", rows["right_trigger"].Label);
        Assert.Equal("Gear up", rows["left_trigger"].Label);
        Assert.Equal("Clutch", rows["b"].Label);
        Assert.Equal("Handbrake", rows["left_shoulder"].Label);
        Assert.Equal("Telemetry up", rows["dpad_up"].Label);
        Assert.Equal("Telemetry down", rows["dpad_down"].Label);
        Assert.Equal("Steer left / previous page", rows["dpad_left"].Label);
        Assert.False(rows["dpad_right"].Other);
        var normal = new ControllerLayout(7).Rows.ToDictionary(r => r.Id);
        Assert.Equal("Previous telemetry page", normal["dpad_left"].Label);
        Assert.Equal("Next telemetry page", normal["dpad_right"].Label);
        Assert.False(normal["dpad_right"].Other);
    }

    [Fact]
    public void Changing_layout_only_renames_keys_and_conflicts()
    {
        using var temp = new TempDir();
        var settings = new ControlsSettings(temp.File("controls.toml"));
        settings.AddKey(Driving, "a", "Z");
        settings.SetKey(Driving, "b", 0, "Z");
        settings.SetKey(Driving, "x", 0, "W");
        Assert.Equal(["Handbrake"], settings.ConflictsWith(Driving, "b"));
        settings.Layout = new ControllerLayout(7);
        Assert.Equal(["Throttle"], settings.ConflictsWith(Driving, "b"));
        Assert.Equal(["Brake"], settings.TakenFrom(Driving, "right_trigger").By);
        Assert.Equal(["Space", "Z"], settings.Keys(Driving, "a"));
        Assert.Equal(ControlsCatalog.Rows(ControlSet.Menu), settings.Rows(ControlSet.Menu));
        settings.Layout = new ControllerLayout(11, swapCamera: true);
        Assert.Equal(["Look back"], settings.ConflictsWith(Driving, "b"));
        Assert.Equal("Look right", settings.Rows(Driving).Single(r => r.Id == "b").Label);
        settings.Save();
        Assert.Contains("driving_a = \"Space,Z\"", File.ReadAllText(temp.File("controls.toml")));
    }

    private static string Record(Profile profile, string fields, string xuid = ProfileStore.SaveXuid)
    {
        var folder = Path.Combine(profile.User, xuid, "4D530910", "00000001", "ForzaProfile");
        Directory.CreateDirectory(folder);
        var save = Path.Combine(folder, "ForzaProfile");
        File.WriteAllBytes(save, [1, 2, 3]);
        var hash = Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(save)));
        Directory.CreateDirectory(Path.Combine(profile.User, "controller-layout"));
        File.WriteAllText(Path.Combine(profile.User, "controller-layout", xuid + ".txt"), $"{fields} {hash}\n");
        return save;
    }

    [Theory]
    [InlineData("E030000047B76145")]
    [InlineData("E040000000000001")]
    [InlineData("E080000000000001")]
    [InlineData("E0C0000000000001")]
    public void Selected_save_and_overrides_choose_only_a_matching_controller_record(string imported)
    {
        using var temp = new TempDir();
        var first = new Profile("one", temp.File("one"), "One", "One", null);
        var second = new Profile("two", temp.File("two"), "Two", "Two", null, Xuid: imported);
        Assert.Null(ControllerLayout.ForProfile(first).Id);
        var save = Record(first, "12 1 1 1 1 1");
        Record(second, "0 0 0 0 0 0");
        Record(second, "7 0 0 0 0 0", imported);
        Assert.Null(WheelLayout.ForProfile(first).Id);
        Assert.Equal(12, ControllerLayout.ForProfile(first).Id);
        Assert.Equal(7, ControllerLayout.ForProfile(second).Id);
        Assert.Equal(0, ControllerLayout.ForProfile(second, "--user_xuid B13EBABEBABEBABE").Id);
        Assert.Null(ControllerLayout.ForProfile(second, "--user_data_root=other").Id);
        Assert.Equal(12, ControllerLayout.ForProfile(first).Id);
        var stamp = File.GetLastWriteTimeUtc(save);
        File.WriteAllBytes(save, [3, 2, 1]);
        File.SetLastWriteTimeUtc(save, stamp);
        Assert.Null(ControllerLayout.ForProfile(first).Id);
        File.Delete(save);
        Assert.Null(ControllerLayout.ForProfile(first).Id);
    }

    [Theory]
    [InlineData("13 0 0 0 0 0")]
    [InlineData("1 0 0 0 0")]
    [InlineData("-1 0 0 0 0 0")]
    [InlineData("0 2 0 0 0 0")]
    [InlineData("0 0 0 0 0 2")]
    public void Bad_records_show_default_actions(string fields)
    {
        using var temp = new TempDir();
        var profile = new Profile("one", temp.Path, "One", "One", null);
        Record(profile, fields);
        var layout = ControllerLayout.ForProfile(profile);
        Assert.Null(layout.Id);
        Assert.Equal(ControlsCatalog.Rows(Driving), layout.Rows);
    }
}
