// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
using Fm4StaticRecomp.Launcher.Core.Profiles;

namespace Fm4StaticRecomp.Launcher.Core.Settings;

// Pad: the pad button name the SDK's wheel_buttons stores; MenuMeaning: what the same button does in menus.
public sealed record WheelAction(string Id, string Label, string Pad, string? MenuMeaning = null)
{
    public bool IsGate => Pad.StartsWith("GEAR", StringComparison.Ordinal) || Pad == "REVERSE";
}

// The IDs name the default actions. They always address the same Xbox buttons in wheel.toml.
public static class WheelActions
{
    public static IReadOnlyList<WheelAction> All { get; } =
    [
        new("shift_up", "Shift up", "RB"),
        new("shift_down", "Shift down", "LB"),
        new("clutch", "Clutch", "A", "select"),
        new("handbrake", "Handbrake", "B", "back"),
        new("rewind", "Rewind", "X"),
        new("look_back", "Look back", "Y"),
        new("start", "Pause", "START"),
        new("back", "Change camera", "BACK"),
        new("dpad_up", "D-pad up", "UP"),
        new("dpad_down", "D-pad down", "DOWN"),
        new("dpad_left", "D-pad left", "LEFT"),
        new("dpad_right", "D-pad right", "RIGHT"),
        .. Enumerable.Range(1, 7).Select(n => new WheelAction($"gear{n}", $"Gear {n}", $"GEAR{n}")),
        new("reverse", "Reverse", "REVERSE"),
    ];

    public static WheelAction Of(string id) =>
        All.FirstOrDefault(a => a.Id == id) ?? throw new ArgumentException($"{id} is not a wheel action.", nameof(id));
}

public sealed class WheelLayout(int? id, bool swapGears = false, bool swapClutch = false,
    bool swapCamera = false, bool rewindOnBack = false)
{
    internal const string Folder = "wheel-layout";

    public static WheelLayout ForProfile(Profile? profile, string commandLine = "") =>
        SavedLayout.Read(profile, commandLine, Folder, 5, 4) is { Id: var layout, Switches: var flags }
            ? new(layout, flags[0], flags[1], flags[2], flags[3]) : new(null);

    public int? Id => id;
    public IReadOnlyList<WheelAction> Actions { get; } = Labels(id, swapGears, swapClutch, swapCamera, rewindOnBack);

    public WheelAction Action(string actionId) => Actions.Single(a => a.Id == actionId);

    public bool SwappedPedals { get; } = swapClutch;

    public string ClutchPrompt => SwappedPedals
        ? "Press the clutch pedal all the way down. This save uses it as the handbrake."
        : "Press the clutch pedal all the way down.";

    public string HandbrakePrompt
    {
        get
        {
            var button = Action("handbrake");
            var lever = SwappedPedals ? "Pull the handbrake lever. This save uses it as the clutch." : "Pull the handbrake.";
            return button.Label == (SwappedPedals ? "Clutch" : "Handbrake")
                ? lever : $"{lever} A button here sends B ({button.Label}).";
        }
    }

    private static IReadOnlyList<WheelAction> Labels(int? id, bool swapGears, bool swapClutch,
        bool swapCamera, bool rewindOnBack)
    {
        // WheelLayouts in gamedb.slt, in the RB, LB, A, B, X, Y order above.
        string[] labels = id switch
        {
            1 => ["Look right", "Look left", "Clutch", "Handbrake", "Change camera", "Look back"],
            2 => ["Handbrake", "Clutch", "Look back", "Look right", "Look left", "Rewind"],
            3 => ["Shift up", "Shift down", "Look back", "Look right", "Look left", "Rewind"],
            4 => ["Throttle", "Brake", "Handbrake", "Shift up", "Shift down", "Rewind"],
            _ => [],
        };
        string DrivingLabel(string label)
        {
            var back = swapCamera ? "Look back" : "Change camera";
            return label switch
            {
                "Shift up" when swapGears => "Shift down",
                "Shift down" when swapGears => "Shift up",
                "Handbrake" when swapClutch => "Clutch",
                "Clutch" when swapClutch => "Handbrake",
                "Look back" when swapCamera => "Change camera",
                "Change camera" => rewindOnBack ? "Rewind" : back,
                "Rewind" when rewindOnBack => back,
                _ => label,
            };
        }
        return WheelActions.All.Select((action, i) =>
            action with { Label = DrivingLabel(i < labels.Length ? labels[i] : action.Label) }).ToArray();
    }
}
