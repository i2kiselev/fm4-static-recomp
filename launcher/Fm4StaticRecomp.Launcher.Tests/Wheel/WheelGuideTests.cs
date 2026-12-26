// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
using Fm4StaticRecomp.Launcher.Core.Settings;
using Fm4StaticRecomp.Launcher.Core.Wheel;
using Fm4StaticRecomp.Launcher.Tests.Settings;

namespace Fm4StaticRecomp.Launcher.Tests.Wheel;

public class WheelGuideTests
{
    private static CaptureResult Axis(int index, bool positive = true) =>
        new("346e:0004", 3, CaptureKind.Axis, index, Rest: 0, Positive: positive);

    private static CaptureResult Button(int index) => new("346e:0004", 3, CaptureKind.Button, index, Rest: 0, Positive: true);

    private static WheelSettings Settings(TempDir temp, string text = "") =>
        new(temp.File("wheel.toml", System.Text.Encoding.UTF8.GetBytes(text)), WheelSchemaTests.Sample(), temp.File("backups"));

    [Fact]
    public void Skipping_clutch_and_handbrake_leaves_them_unset()
    {
        using var temp = new TempDir();
        var settings = Settings(temp, "wheel_clutch = \"axis2\"\nwheel_handbrake = \"axis3\"\n");
        var guide = new WheelGuide(settings);
        Assert.Equal("Turn the wheel all the way to the left.", guide.Prompt);
        guide.Accept(Axis(0, positive: false));
        Assert.Equal("Press the throttle pedal all the way down.", guide.Prompt);
        guide.Accept(Axis(1));
        guide.Accept(Axis(4));
        Assert.Equal(WheelGuideStep.Clutch, guide.Current);
        Assert.True(guide.CanSkip);
        guide.Skip();
        Assert.Equal("Pull the handbrake. Or press SKIP.", guide.Prompt);
        guide.Skip();
        foreach (var index in new[] { 13, 12, 37, 0, 1 })
        {
            Assert.False(guide.Done);
            Assert.False(guide.CanSkip);
            guide.Accept(Button(index));
        }
        foreach (var direction in new[] { "up", "down", "left", "right" })
        {
            Assert.True(guide.CanSkip);
            Assert.Contains(direction, guide.Prompt);
            guide.Skip();
            Assert.Null(settings.Button("dpad_" + direction));
        }
        Assert.True(guide.Done);
        Assert.Null(settings.Axis(WheelAxis.Clutch));
        Assert.Null(settings.Axis(WheelAxis.Handbrake));
        Assert.Equal("346e:0004|axis0", settings.Axis(WheelAxis.Steering));
        Assert.False(settings.SteeringInvert);
        Assert.Equal("346e:0004|axis1", settings.Axis(WheelAxis.Throttle));
        Assert.Equal("346e:0004|axis4", settings.Axis(WheelAxis.Brake));
        Assert.Equal("346e:0004|13", settings.Button("shift_up"));
        Assert.Equal("346e:0004|12", settings.Button("shift_down"));
        Assert.Equal("346e:0004|37", settings.Button("start"));
        Assert.Equal("346e:0004|0", settings.Button("clutch"));
        Assert.Equal("346e:0004|1", settings.Button("handbrake"));
    }

    [Theory]
    [InlineData(0, "Shift up", "Shift down", "Clutch", "Handbrake")]
    [InlineData(1, "Look right", "Look left", "Clutch", "Handbrake")]
    [InlineData(2, "Handbrake", "Clutch", "Look back", "Look right")]
    [InlineData(3, "Shift up", "Shift down", "Look back", "Look right")]
    [InlineData(4, "Throttle", "Brake", "Handbrake", "Shift up")]
    public void Guide_describes_the_same_Xbox_targets_in_each_save(int id, string rb, string lb, string a, string b)
    {
        using var temp = new TempDir();
        var settings = Settings(temp);
        var guide = new WheelGuide(settings, new WheelLayout(id));
        guide.Accept(Axis(0));
        guide.Accept(Axis(1));
        guide.Accept(Axis(2));
        guide.Skip();
        if (b != "Handbrake") Assert.Contains(b, guide.Prompt);
        guide.Skip();
        Assert.Contains(rb, guide.Prompt);
        guide.Accept(Button(13));
        Assert.Contains(lb, guide.Prompt);
        guide.Accept(Button(12));
        guide.Accept(Button(37));
        Assert.Contains(a, guide.Prompt);
        guide.Accept(Button(0));
        Assert.Contains(b, guide.Prompt);
        guide.Accept(Button(1));
        Assert.Null(settings.Save());
        Assert.Contains("RB=346e:0004|13,LB=346e:0004|12,START=346e:0004|37,A=346e:0004|0,B=346e:0004|1",
            File.ReadAllText(temp.File("wheel.toml")));
    }

    [Fact]
    public void Swapped_analog_controls_keep_their_axis_targets()
    {
        using var temp = new TempDir();
        var settings = Settings(temp);
        var guide = new WheelGuide(settings, new WheelLayout(0, swapClutch: true));
        guide.Accept(Axis(0));
        guide.Accept(Axis(1));
        guide.Accept(Axis(2));
        Assert.Contains("handbrake", guide.Prompt);
        guide.Accept(Axis(3));
        Assert.Contains("clutch", guide.Prompt);
        guide.Accept(Axis(4));
        Assert.Equal("346e:0004|axis3", settings.Axis(WheelAxis.Clutch));
        Assert.Equal("346e:0004|axis4", settings.Axis(WheelAxis.Handbrake));
    }

    [Fact]
    public void A_handbrake_button_answers_menu_back()
    {
        using var temp = new TempDir();
        var settings = Settings(temp);
        var guide = new WheelGuide(settings);
        guide.Accept(Axis(0));
        Assert.True(settings.SteeringInvert);
        guide.Accept(Axis(1));
        guide.Accept(Axis(4));
        guide.Accept(Axis(2));
        guide.Accept(Button(5));
        guide.Accept(Button(13));
        guide.Accept(Button(12));
        guide.Accept(Button(37));
        Assert.Equal(WheelGuideStep.MenuSelect, guide.Current);
        guide.Accept(Button(0));
        guide.Accept(Button(22));
        guide.Accept(Button(23));
        guide.Accept(new CaptureResult("abcd:1234", 4, CaptureKind.Hat, 1, 0, true, "left"));
        guide.Skip();
        Assert.True(guide.Done);
        Assert.Equal("346e:0004|22", settings.Button("dpad_up"));
        Assert.Equal("346e:0004|23", settings.Button("dpad_down"));
        Assert.Equal("abcd:1234|h1.left", settings.Button("dpad_left"));
        Assert.Null(settings.Button("dpad_right"));
        Assert.Equal("346e:0004|5", settings.Button("handbrake"));
        Assert.Equal("346e:0004|axis2", settings.Axis(WheelAxis.Clutch));
    }

    [Fact]
    public void Pedal_captures_skip_the_axes_taken_by_earlier_steps()
    {
        using var temp = new TempDir();
        var guide = new WheelGuide(Settings(temp));
        guide.Accept(Axis(0));
        guide.Accept(Axis(1));
        var capture = guide.NewCapture();
        capture.Feed(WheelCaptureTests.State([0, -32768, 0, 0, -32768]), [WheelCaptureTests.R5]);
        capture.Feed(WheelCaptureTests.State([30000, 30000, 0, 0, -32768]), [WheelCaptureTests.R5]);
        Assert.Null(capture.Result);
    }
}
