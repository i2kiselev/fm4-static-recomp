// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
using Fm4StaticRecomp.Launcher.Core.Profiles;

namespace Fm4StaticRecomp.Launcher.Core.Settings;

public sealed class ControllerLayout(int? id, bool dpadSteering = false, bool swapGears = false,
    bool swapClutch = false, bool swapCamera = false, bool rewindOnBack = false)
{
    internal const string Folder = "controller-layout";

    public static ControllerLayout ForProfile(Profile? profile, string commandLine = "") =>
        SavedLayout.Read(profile, commandLine, Folder, 13, 5) is { Id: var layout, Switches: var flags }
            ? new(layout, flags[0], flags[1], flags[2], flags[3], flags[4]) : new(null);

    public int? Id => id;
    public IReadOnlyList<ControlRow> Rows { get; } =
        DrivingRows(id, dpadSteering, swapGears, swapClutch, swapCamera, rewindOnBack);

    private static IReadOnlyList<ControlRow> DrivingRows(int? id, bool dpadSteering, bool swapGears,
        bool swapClutch, bool swapCamera, bool rewindOnBack)
    {
        var defaults = ControlsCatalog.Rows(ControlSet.Driving);
        if (id is null) return defaults;
        var rows = defaults.ToDictionary(r => r.Id);
        void Set(string target, string label, bool other = false) =>
            rows[target] = rows[target] with { Label = label, Other = other };

        // ControllerLayouts in gamedb.slt, indexed by Xbox target. Key assignments stay on the target.
        string[] targets = ["a", "b", "x", "y", "left_shoulder", "right_shoulder", "left_trigger", "right_trigger"];
        string[] labels = id switch
        {
            1 => ["Gear down", "Handbrake", "Gear up"],
            2 => ["Gear down", "Gear up", "Handbrake"],
            3 => ["Handbrake", "Rewind", "Gear down", "Gear up"],
            4 => ["Handbrake", "Gear down", "Rewind", "Gear up"],
            5 => ["Clutch", "Handbrake", "Rewind", "Look straight back", "Gear down", "Gear up"],
            6 => ["Look straight back", "Handbrake", "Rewind", "Clutch", "Gear down", "Gear up"],
            7 => ["Throttle", "Handbrake", "Brake", "Rewind", "Clutch", "Look straight back", "Gear down", "Gear up"],
            8 => ["Throttle", "Brake", "Handbrake", "Rewind", "Gear down", "Gear up", "Clutch", "Look straight back"],
            9 => ["Look back", "Look right", "Look left", "Rewind", "Gear down", "Gear up"],
            10 => ["Look back", "Look right", "Look left", "Rewind", "Clutch", "Handbrake"],
            11 => ["Look back", "Look right", "Look left", "Rewind", "Gear down", "Gear up", "Clutch", "Handbrake"],
            12 => ["Handbrake", "Gear up", "Gear down", "Rewind", "Look straight back", "Clutch", "Throttle", "Brake"],
            _ => [],
        };
        for (var i = 0; i < labels.Length; i++) Set(targets[i], labels[i]);
        if (id is 9 or 10 or 11)
        {
            Set("rstick_up", id == 9 ? "Clutch" : id == 10 ? "Gear down" : "Throttle");
            Set("rstick_down", id == 9 ? "Handbrake" : id == 10 ? "Gear up" : "Brake");
            Set("rstick_left", "Right stick left", true);
            Set("rstick_right", "Right stick right", true);
        }
        if (dpadSteering)
        {
            Set("dpad_left", "Steer left / previous page");
            Set("dpad_right", "Steer right / next page");
        }

        string Switched(string action)
        {
            var back = swapCamera ? "Look straight back" : "Camera";
            return action switch
            {
                "Gear up" when swapGears => "Gear down",
                "Gear down" when swapGears => "Gear up",
                "Clutch" when swapClutch => "Handbrake",
                "Handbrake" when swapClutch => "Clutch",
                "Look straight back" when swapCamera => "Camera",
                "Camera" => rewindOnBack ? "Rewind" : back,
                "Rewind" when rewindOnBack => back,
                _ => action,
            };
        }
        return defaults.Select(r => rows[r.Id]).Select(r => r with { Label = Switched(r.Label) }).ToArray();
    }
}
