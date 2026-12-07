// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
namespace Fm4StaticRecomp.Launcher.Core.Settings;

// The launcher's window sizes, in real pixels. Another size goes through COMMAND-LINE OPTIONS.
public static class WindowSizes
{
    public const string RatioKey = "fm4_aspect_ratio";

    // The shape the game keeps its window in for AUTO and 16:9 (src\built_in_defaults.cpp window_aspect_ratio).
    private const int AspectWidth = 16, AspectHeight = 9;

    public static readonly IReadOnlyList<(int Width, int Height)> All =
        new[] { 720, 900, 1080, 1440, 2160 }.Select(height => (height * AspectWidth / AspectHeight, height)).ToList();

    // The other shapes ASPECT RATIO names. The window takes the shape, so these sizes are of it exactly.
    private static readonly Dictionary<string, IReadOnlyList<(int Width, int Height)>> ByRatio = new()
    {
        ["16:10"] = [(1280, 800), (1920, 1200), (2560, 1600)],
        ["21:9"] = [(1680, 720), (2520, 1080), (3360, 1440)],
        ["32:9"] = [(2560, 720), (3840, 1080), (5120, 1440)],
    };

    private static readonly IReadOnlyList<(int Width, int Height)> Every =
        All.Concat(ByRatio.Values.SelectMany(sizes => sizes)).ToList();

    public static readonly (int Width, int Height) Default = All[0];

    public static string Label((int Width, int Height) size) => $"{size.Width}x{size.Height}";

    // Any listed size, of any shape: which shape the game uses is its graphics.toml's to say.
    public static (int Width, int Height) Parse(string? label) =>
        Every.Where(s => Label(s) == label).DefaultIfEmpty(Default).First();

    // The sizes of the shape ASPECT RATIO names; AUTO and 16:9 keep the window 16:9.
    public static IReadOnlyList<(int Width, int Height)> For(string ratio) => ByRatio.GetValueOrDefault(ratio) ?? All;

    // The size of that shape with the nearest height, the smaller on a tie; `size` itself when it is listed.
    public static (int Width, int Height) Nearest(string ratio, (int Width, int Height) size) =>
        For(ratio).OrderBy(s => Math.Abs(s.Height - size.Height)).ThenBy(s => s.Height).First();

    // Smaller than the display, whose whole height would push the title bar off it; the smallest
    // and the chosen one always stay.
    public static IReadOnlyList<(int Width, int Height)> Fitting((int Width, int Height)? display, (int Width, int Height) chosen) =>
        Of(chosen).Where(s => s == Default || s == chosen || display is not { } d || (s.Width < d.Width && s.Height < d.Height)).ToList();

    // The picture the game shows in an output (src\ultrawide.h AspectScale and FitAspectRatio): the output's own
    // under AUTO, or for a forced shape the output already has; else that shape fitted in as the presenter does.
    public static (int Width, int Height) Fitted(string ratio, (int Width, int Height) output)
    {
        var forced = ratio switch { "16:9" => 16.0 / 9, "16:10" => 1.6, "21:9" => 21.0 / 9, "32:9" => 32.0 / 9, _ => 0 };
        var own = (double)output.Width / output.Height;
        if (forced == 0 || Math.Abs(own / forced - 1) < 0.03) return output;
        var x = (long)Math.Round(forced * 10000, MidpointRounding.AwayFromZero);
        const long y = 10000;
        if ((long)output.Width * y > (long)output.Height * x)
        {
            var height = Rescale(output.Width, y, x);
            return height > output.Height ? ((int)Rescale(output.Height, x, y), output.Height) : (output.Width, (int)height);
        }
        var width = Rescale(output.Height, x, y);
        return width > output.Width ? (output.Width, (int)Rescale(output.Width, y, x)) : ((int)width, output.Height);
    }

    private static long Rescale(long value, long to, long from) => (value * to + from / 2) / from;

    // The list `size` is listed in: its shape's, else the 16:9 one.
    private static IReadOnlyList<(int Width, int Height)> Of((int Width, int Height) size) =>
        ByRatio.Values.Prepend(All).FirstOrDefault(list => list.Contains(size)) ?? All;
}
