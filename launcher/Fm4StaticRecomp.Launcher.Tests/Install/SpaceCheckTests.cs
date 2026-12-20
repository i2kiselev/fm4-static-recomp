// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
using Fm4StaticRecomp.Launcher.Core.Install;
using Fm4StaticRecomp.Launcher.Core.Pfp4;

namespace Fm4StaticRecomp.Launcher.Tests.Install;

public class SpaceCheckTests
{
    [Fact]
    public void Adds_the_parts_still_to_be_written_and_the_margin()
    {
        Assert.Equal(7_600_000_000 + 2_800_000_000 + 2_000_000_000 + 1_200_000_000 + 2_000_000_000L, SpaceCheck.Needed(true, true, true, true, false));
        Assert.Equal(1_200_000_000 + 2_000_000_000L, SpaceCheck.Needed(false, false, false, true, false));
    }

    [Fact]
    public void Linux_counts_only_pending_content_and_reserves_space_once()
    {
        const long gib = 1L << 30;
        Assert.Equal(13 * gib, SpaceCheck.LinuxNeeded(false, false, true, false));
        Assert.Equal(21 * gib, SpaceCheck.LinuxNeeded(true, false, true, false));
        Assert.Equal(21 * gib + SpaceCheck.Disc2, SpaceCheck.LinuxNeeded(true, true, true, false));
        Assert.Equal(21 * gib + SpaceCheck.Pfp4Content, SpaceCheck.LinuxNeeded(true, false, true, true));
        Assert.Equal(2 * gib + SpaceCheck.Disc2, SpaceCheck.LinuxNeeded(false, true, false, false));
        Assert.Equal(0, SpaceCheck.LinuxNeeded(false, false, false, false));
    }

    [Theory]
    [InlineData(false, 13)]
    [InlineData(true, 21)]
    public void Linux_accepts_the_exact_boundary_and_rejects_one_byte_less(bool disc1, long gib)
    {
        var needed = SpaceCheck.LinuxNeeded(disc1, false, true, false);
        var free = gib << 30;
        Assert.Null(SpaceCheck.Problem("/data", needed, _ => free, linux: true));
        Assert.Contains($"{gib} GiB needed, {gib - 1}.9 GiB free",
            SpaceCheck.Problem("/data", needed, _ => free - 1, linux: true)!);
    }

    [Fact]
    public void Linux_compatible_update_needs_five_GiB_even_on_retry()
    {
        const long free = 5L << 30;
        Assert.Null(SpaceCheck.Problem("/source", SpaceCheck.LinuxUpdate, _ => free, linux: true));
        Assert.Contains("5 GiB needed, 4.9 GiB free",
            SpaceCheck.Problem("/source", SpaceCheck.LinuxUpdate, _ => free - 1, linux: true)!);
    }

    [Fact]
    public void Names_both_figures_when_space_is_short()
    {
        var needed = SpaceCheck.Needed(true, true, true, true, false);
        Assert.Null(SpaceCheck.Problem(@"C:\G\data", needed, _ => needed));
        Assert.Contains("needs 15.6 GB, 9.0 GB free", SpaceCheck.Problem(@"C:\G\data", needed, _ => 9_000_000_000)!);
    }

    [Fact]
    public void A_pfp4_install_needs_its_content_space()
    {
        var real = Path.GetFullPath(Path.Combine(AppContext.BaseDirectory, "../../../../../config/pfp4-1.3.json"));
        Assert.True(SpaceCheck.Pfp4Content >= Pfp4Installer.ContentBytes(Pfp4Manifest.Load(real)));
        Assert.Equal(SpaceCheck.Pfp4Content, SpaceCheck.Needed(true, false, true, true, true) - SpaceCheck.Needed(true, false, true, true, false));
    }
}
