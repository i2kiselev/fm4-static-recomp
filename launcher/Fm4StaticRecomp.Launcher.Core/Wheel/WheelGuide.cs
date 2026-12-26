// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
using Fm4StaticRecomp.Launcher.Core.Settings;

namespace Fm4StaticRecomp.Launcher.Core.Wheel;

public enum WheelGuideStep { TurnLeft, Throttle, Brake, Clutch, Handbrake, ShiftUp, ShiftDown, Pause, MenuSelect, MenuBack, DpadUp, DpadDown, DpadLeft, DpadRight }

// The first-time set-up: one input per step, written into the settings as it is accepted.
public sealed class WheelGuide(WheelSettings settings, WheelLayout? layout = null)
{
    private static readonly Dictionary<WheelGuideStep, string> Prompts = new()
    {
        [WheelGuideStep.TurnLeft] = "Turn the wheel all the way to the left.",
        [WheelGuideStep.Throttle] = "Press the throttle pedal all the way down.",
        [WheelGuideStep.Brake] = "Press the brake pedal all the way down.",
        [WheelGuideStep.Pause] = "Press the button you want for pausing the game.",
        [WheelGuideStep.DpadUp] = "Press D-pad up, or press SKIP to leave it unbound.",
        [WheelGuideStep.DpadDown] = "Press D-pad down, or press SKIP to leave it unbound.",
        [WheelGuideStep.DpadLeft] = "Press D-pad left, or press SKIP to leave it unbound.",
        [WheelGuideStep.DpadRight] = "Press D-pad right, or press SKIP to leave it unbound.",
    };

    // The setup steps keep their Xbox targets even when another layout changes their driving actions.
    private static readonly Dictionary<WheelGuideStep, string> ButtonActions = new()
    {
        [WheelGuideStep.ShiftUp] = "shift_up",
        [WheelGuideStep.ShiftDown] = "shift_down",
        [WheelGuideStep.Pause] = "start",
        [WheelGuideStep.MenuSelect] = "clutch",
        [WheelGuideStep.MenuBack] = "handbrake",
        [WheelGuideStep.DpadUp] = "dpad_up",
        [WheelGuideStep.DpadDown] = "dpad_down",
        [WheelGuideStep.DpadLeft] = "dpad_left",
        [WheelGuideStep.DpadRight] = "dpad_right",
    };

    private readonly List<(uint, int)> _takenAxes = [];
    private readonly HashSet<string> _setActions = [];

    public WheelGuideStep? Current { get; private set; } = WheelGuideStep.TurnLeft;
    public bool Done => Current is null;
    private readonly WheelLayout _layout = layout ?? new(null);

    public string? Prompt => Current switch
    {
        null => null,
        WheelGuideStep.Clutch => _layout.ClutchPrompt + " Or press SKIP.",
        WheelGuideStep.Handbrake => _layout.HandbrakePrompt + " Or press SKIP.",
        WheelGuideStep.ShiftUp or WheelGuideStep.ShiftDown =>
            $"Pull the paddle or press the button for {Target(Current.Value)}.",
        WheelGuideStep.MenuSelect => $"Press the button for selecting in menus. While driving it sends {Target(Current.Value)}.",
        WheelGuideStep.MenuBack => $"Press the button for going back in menus. While driving it sends {Target(Current.Value)}.",
        _ => Prompts[Current.Value],
    };

    private string Target(WheelGuideStep step)
    {
        var action = _layout.Action(ButtonActions[step]);
        return $"{action.Label} ({action.Pad})";
    }

    public bool CanSkip => Current is WheelGuideStep.Clutch or WheelGuideStep.Handbrake or >= WheelGuideStep.DpadUp;

    public WheelCapture NewCapture() => Current switch
    {
        WheelGuideStep.TurnLeft => WheelCapture.ForAxis(steering: true, _takenAxes),
        WheelGuideStep.Throttle or WheelGuideStep.Brake or WheelGuideStep.Clutch => WheelCapture.ForAxis(steering: false, _takenAxes),
        WheelGuideStep.Handbrake => WheelCapture.ForAxisOrButton(_takenAxes),
        null => throw new InvalidOperationException("The set-up is done."),
        _ => WheelCapture.ForButton(),
    };

    public void Accept(CaptureResult result)
    {
        var step = Current ?? throw new InvalidOperationException("The set-up is done.");
        if (result.Kind == CaptureKind.Axis) _takenAxes.Add((result.DeviceId, result.Index));
        switch (step)
        {
            case WheelGuideStep.TurnLeft:
                settings.SetAxis(WheelAxis.Steering, AxisBinding(result));
                // Left should read negative.
                settings.SteeringInvert = result.Positive;
                break;
            case WheelGuideStep.Throttle:
                settings.SetAxis(WheelAxis.Throttle, AxisBinding(result));
                break;
            case WheelGuideStep.Brake:
                settings.SetAxis(WheelAxis.Brake, AxisBinding(result));
                break;
            case WheelGuideStep.Clutch:
                settings.SetAxis(WheelAxis.Clutch, AxisBinding(result));
                break;
            case WheelGuideStep.Handbrake when result.Kind == CaptureKind.Axis:
                settings.SetAxis(WheelAxis.Handbrake, result.Binding);
                settings.SetButton("handbrake", null);
                break;
            case WheelGuideStep.Handbrake:
                settings.SetAxis(WheelAxis.Handbrake, null);
                SetButton("handbrake", result);
                break;
            default:
                SetButton(ButtonActions[step], result);
                break;
        }
        Advance();
    }

    public void Skip()
    {
        if (!CanSkip) throw new InvalidOperationException($"{Current} cannot be skipped.");
        if (Current is >= WheelGuideStep.DpadUp)
            settings.SetButton(ButtonActions[Current.Value], null);
        else
        {
            settings.SetAxis(Current == WheelGuideStep.Clutch ? WheelAxis.Clutch : WheelAxis.Handbrake, null);
            if (Current == WheelGuideStep.Handbrake) settings.SetButton("handbrake", null);
        }
        Advance();
    }

    private void SetButton(string action, CaptureResult result)
    {
        if (result.Kind == CaptureKind.Axis) throw new ArgumentException("A button step needs a button.", nameof(result));
        settings.SetButton(action, result.Binding);
        _setActions.Add(action);
    }

    private static string AxisBinding(CaptureResult result) =>
        result.Kind == CaptureKind.Axis ? result.Binding : throw new ArgumentException("This step needs an axis.", nameof(result));

    // Menu select and back are asked only when no earlier step of this run gave pad A or B a button.
    private void Advance()
    {
        var next = Current is { } step && step < WheelGuideStep.DpadRight ? step + 1 : (WheelGuideStep?)null;
        while (next is { } candidate && ButtonActions.TryGetValue(candidate, out var action)
               && candidate is WheelGuideStep.MenuSelect or WheelGuideStep.MenuBack && _setActions.Contains(action))
            next = candidate + 1;
        Current = next;
    }
}
