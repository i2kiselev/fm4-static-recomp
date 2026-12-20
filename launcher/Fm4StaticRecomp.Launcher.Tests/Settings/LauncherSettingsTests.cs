// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
using Fm4StaticRecomp.Launcher.Core.Settings;

namespace Fm4StaticRecomp.Launcher.Tests.Settings;

public class LauncherSettingsTests
{
    [Fact]
    public void Existing_settings_do_not_opt_into_audio_compatibility()
    {
        using var temp = new TempDir();
        var path = Path.Combine(temp.Path, "launcher.toml");
        Assert.False(LauncherSettings.Load(path).AudioCompatibility);
        File.WriteAllText(path, "audio_pop_fix = true\ncompat = true\n");
        var settings = LauncherSettings.Load(path);
        Assert.False(settings.AudioCompatibility);
        settings.AudioCompatibility = true;
        settings.Save();
        Assert.True(LauncherSettings.Load(path).AudioCompatibility);
        settings.AudioCompatibility = false;
        settings.Save();
        Assert.False(LauncherSettings.Load(path).AudioCompatibility);
    }

    [Fact]
    public void Music_options_default_to_the_console_and_survive_save()
    {
        using var temp = new TempDir();
        var path = Path.Combine(temp.Path, "launcher.toml");
        File.WriteAllText(path, "audio_pop_fix = true\n");
        var settings = LauncherSettings.Load(path);
        Assert.False(settings.KeepMusicOnCrash);
        Assert.False(settings.LightMusicFilter);
        (settings.KeepMusicOnCrash, settings.LightMusicFilter) = (true, true);
        settings.Save();
        Assert.Contains("music_filter = \"light\"", File.ReadAllText(path));
        var reloaded = LauncherSettings.Load(path);
        Assert.True(reloaded.KeepMusicOnCrash);
        Assert.True(reloaded.LightMusicFilter);
        (reloaded.KeepMusicOnCrash, reloaded.LightMusicFilter) = (false, false);
        reloaded.Save();
        Assert.Contains("music_filter = \"default\"", File.ReadAllText(path));
        Assert.False(LauncherSettings.Load(path).LightMusicFilter);
    }

    [Fact]
    public void Start_on_the_main_menu_requires_opt_in_and_survives_save()
    {
        using var temp = new TempDir();
        var path = Path.Combine(temp.Path, "launcher.toml");
        File.WriteAllText(path, "audio_pop_fix = true\n");
        var settings = LauncherSettings.Load(path);
        Assert.False(settings.SkipTitleScreen);
        settings.SkipTitleScreen = true;
        settings.Save();
        Assert.True(LauncherSettings.Load(path).SkipTitleScreen);
        settings.SkipTitleScreen = false;
        settings.Save();
        Assert.False(LauncherSettings.Load(path).SkipTitleScreen);
    }

    [Fact]
    public void Music_folder_settings_survive_save_and_can_restore_originals_independently()
    {
        using var temp = new TempDir();
        var path = Path.Combine(temp.Path, "launcher.toml");
        var settings = LauncherSettings.Load(path);
        Assert.Null(settings.MenuMusicFolder);
        Assert.Null(settings.RaceMusicFolder);
        settings.MenuMusicFolder = @"C:\Музыка\Menu tracks";
        settings.RaceMusicFolder = @"D:\Music\Races";
        settings.Save();
        var loaded = LauncherSettings.Load(path);
        Assert.Equal(settings.MenuMusicFolder, loaded.MenuMusicFolder);
        Assert.Equal(settings.RaceMusicFolder, loaded.RaceMusicFolder);
        loaded.MenuMusicFolder = null;
        loaded.Save();
        loaded = LauncherSettings.Load(path);
        Assert.Null(loaded.MenuMusicFolder);
        Assert.Equal(settings.RaceMusicFolder, loaded.RaceMusicFolder);
    }

    [Fact]
    public void A_missing_file_gives_the_defaults()
    {
        using var temp = new TempDir();
        var settings = LauncherSettings.Load(Path.Combine(temp.Path, "launcher.toml"));
        Assert.True(settings.SkipIntro);
        Assert.False(settings.SkipTitleScreen);
        Assert.False(settings.ShowFps);
        Assert.True(settings.ControllerVibration);
        Assert.True(settings.AsyncReadbacks);
        Assert.False(settings.PresentViaDxgi);
        Assert.False(settings.Windowed);
        Assert.Equal((1280, 720), settings.WindowSize);
        Assert.False(settings.Compat);
        Assert.False(settings.Diagnostic30Fps);
        Assert.False(settings.UseVisualStudioInstaller);
        Assert.Equal(0, settings.BuildJobs);
        Assert.Equal(100, settings.VibrationStrength);
        Assert.True(settings.AudioPopFix);
        Assert.Null(settings.ActiveProfile);
        Assert.Null(settings.ActiveVersion);
        Assert.Null(settings.PreviousVersion);
        Assert.Null(settings.AcceptedMicrosoftLicence);
        Assert.Equal("en-US", settings.Language);
        Assert.Equal("", settings.CommandLineOptions);
        Assert.Null(settings.SavesFolder);
    }

    [Fact]
    public void The_window_settings_round_trip()
    {
        using var temp = new TempDir();
        var path = Path.Combine(temp.Path, "launcher.toml");
        var settings = LauncherSettings.Load(path);
        settings.Windowed = true;
        settings.WindowSize = (1920, 1080);
        settings.Save();
        var loaded = LauncherSettings.Load(path);
        Assert.True(loaded.Windowed);
        Assert.Equal((1920, 1080), loaded.WindowSize);
    }

    [Theory]
    [InlineData("1000x500")]
    [InlineData("big")]
    public void A_window_size_not_on_the_list_falls_back_to_the_default(string written)
    {
        using var temp = new TempDir();
        var path = Path.Combine(temp.Path, "launcher.toml");
        File.WriteAllText(path, $"window_size = \"{written}\"");
        Assert.Equal((1280, 720), LauncherSettings.Load(path).WindowSize);
    }

    [Fact]
    public void Offers_only_sizes_that_fit_even_when_the_saved_window_is_too_large()
    {
        Assert.Equal([(1280, 720), (1600, 900), (1920, 1080), (2560, 1440)], WindowSizes.Fitting("auto", (2560, 1440)));
        Assert.Equal([(1280, 720)], WindowSizes.Fitting("16:9", (1366, 768)));
        Assert.Equal((1280, 720), WindowSizes.Nearest("auto", (2560, 1440), (1366, 768)));
    }

    [Fact]
    public void Switching_to_32_by_9_uses_the_full_width_without_exceeding_it()
    {
        Assert.Equal([(2560, 720)], WindowSizes.Fitting("32:9", (2560, 1440)));
        Assert.Equal((2560, 720), WindowSizes.Nearest("32:9", (1920, 1080), (2560, 1440)));
        Assert.Equal((2560, 720), WindowSizes.Nearest("32:9", (3840, 1080), (2560, 1440)));
        Assert.Equal((3840, 1080), WindowSizes.Nearest("32:9", (1920, 1080), (3840, 2160)));
    }

    [Theory]
    [InlineData("auto", 2560, 1440)]
    [InlineData("16:9", 3840, 2160)]
    [InlineData("16:10", 2560, 1600)]
    [InlineData("21:9", 3360, 1440)]
    [InlineData("32:9", 5120, 1440)]
    public void Native_client_size_survives_display_scaling(string ratio, int w, int h)
    {
        Assert.Equal((w, h), WindowSizes.Fitting(ratio, (w, h), 1.5).Last());
        Assert.Equal((w, h), WindowSizes.Nearest(ratio, (w, h), (w, h), 1.5));
        Assert.DoesNotContain((w, h), WindowSizes.Fitting(ratio, (w, h - 1)));
    }

    [Fact]
    public void A_sub_720p_fallback_reserves_scaled_title_bar_space() =>
        Assert.Equal([(912, 513)], WindowSizes.Fitting("auto", (1024, 576), 1.5));

    [Theory]
    [InlineData("32:9", 1920, 1080, 1920, 540)]
    [InlineData("21:9", 1366, 768, 1365, 585)]
    [InlineData("16:10", 1280, 800, 1280, 800)]
    [InlineData("auto", 1280, 720, 1280, 720)]
    public void A_smaller_window_keeps_its_shape_and_round_trips(string ratio, int w, int h, int width, int height)
    {
        Assert.Equal([(width, height)], WindowSizes.Fitting(ratio, (w, h)));
        using var temp = new TempDir();
        var path = Path.Combine(temp.Path, "launcher.toml");
        var settings = LauncherSettings.Load(path);
        settings.WindowSize = WindowSizes.Nearest(ratio, WindowSizes.Default, (w, h));
        settings.Save();
        Assert.Equal((width, height), LauncherSettings.Load(path).WindowSize);
    }

    [Fact]
    public void Offers_every_window_size_on_an_unknown_display() =>
        Assert.Equal(WindowSizes.All, WindowSizes.Fitting("auto", null));

    [Fact]
    public void Lists_the_sizes_of_each_ratio()
    {
        Assert.Equal([(1280, 800), (1920, 1200), (2560, 1600)], WindowSizes.For("16:10"));
        Assert.Equal([(1680, 720), (2520, 1080), (3360, 1440)], WindowSizes.For("21:9"));
        Assert.Equal([(2560, 720), (3840, 1080), (5120, 1440)], WindowSizes.For("32:9"));
        Assert.Equal(WindowSizes.All, WindowSizes.For("auto"));
        Assert.Equal(WindowSizes.All, WindowSizes.For("16:9"));
        Assert.Equal(WindowSizes.All, WindowSizes.For("4:3"));
    }

    [Fact]
    public void Keeps_a_saved_size_of_another_ratio_until_the_panel_maps_it()
    {
        Assert.Equal((2520, 1080), WindowSizes.Parse("2520x1080"));
        Assert.Equal(WindowSizes.Default, WindowSizes.Parse("1920x800"));
    }

    [Fact]
    public void Shows_the_nearest_size_of_a_ratio_when_the_saved_one_is_of_another()
    {
        Assert.Equal((2520, 1080), WindowSizes.Nearest("21:9", (1920, 1080)));
        Assert.Equal((1920, 1080), WindowSizes.Nearest("16:9", (2520, 1080)));
        Assert.Equal((1280, 720), WindowSizes.Nearest("16:9", (1280, 800)));
        Assert.Equal((2520, 1080), WindowSizes.Nearest("21:9", (2520, 1080)));
        Assert.Equal((3840, 1080), WindowSizes.Nearest("32:9", (1920, 1080)));
    }

    [Fact]
    public void Offers_a_ratio_s_sizes_by_the_display()
    {
        Assert.Equal([(1680, 720), (2520, 1080)], WindowSizes.Fitting("21:9", (2560, 1440)));
        Assert.Equal([(1680, 720)], WindowSizes.Fitting("21:9", (1920, 1080)));
    }

    [Fact]
    public void Fits_a_ratio_into_the_screen_as_the_game_does()
    {
        Assert.Equal((1920, 823), WindowSizes.Fitted("21:9", (1920, 1080)));
        Assert.Equal((1728, 1080), WindowSizes.Fitted("16:10", (1920, 1080)));
        Assert.Equal((1920, 540), WindowSizes.Fitted("32:9", (1920, 1080)));
        Assert.Equal((1920, 1080), WindowSizes.Fitted("16:9", (1920, 1200)));
        Assert.Equal((2560, 1080), WindowSizes.Fitted("21:9", (2560, 1080)));
        Assert.Equal((3440, 1440), WindowSizes.Fitted("21:9", (3440, 1440)));
        Assert.Equal((1920, 1200), WindowSizes.Fitted("auto", (1920, 1200)));
    }

    [Fact]
    public void Round_trips_every_property()
    {
        using var temp = new TempDir();
        var path = Path.Combine(temp.Path, "config", "launcher.toml");
        var settings = LauncherSettings.Load(path);
        settings.ActiveProfile = "main";
        settings.ActiveVersion = "0.2.0";
        settings.PreviousVersion = "0.1.3";
        settings.SkipIntro = false;
        settings.SkipTitleScreen = true;
        settings.ShowFps = true;
        settings.ControllerVibration = false;
        settings.AsyncReadbacks = false;
        settings.PresentViaDxgi = true;
        settings.Compat = true;
        settings.Diagnostic30Fps = true;
        settings.BuildJobs = 6;
        settings.VibrationStrength = 160;
        settings.AudioPopFix = false;
        settings.AcceptedMicrosoftLicence = "https://a https://b";
        settings.UseVisualStudioInstaller = true;
        settings.Language = "ru";
        settings.CommandLineOptions = "--fm4_dlc_packages=\"D:\\My DLC\" --present_upscaler_view=motion";
        settings.SavesFolder = @"D:\FM4 Saves";
        settings.Save();
        var read = LauncherSettings.Load(path);
        Assert.Equal("--fm4_dlc_packages=\"D:\\My DLC\" --present_upscaler_view=motion", read.CommandLineOptions);
        Assert.Equal(("main", "0.2.0", "0.1.3"), (read.ActiveProfile, read.ActiveVersion, read.PreviousVersion));
        Assert.Equal((false, false, true, true, true), (read.SkipIntro, read.AsyncReadbacks, read.PresentViaDxgi, read.Compat,
            read.UseVisualStudioInstaller));
        Assert.True(read.SkipTitleScreen);
        Assert.True(read.ShowFps);
        Assert.False(read.ControllerVibration);
        Assert.True(read.Diagnostic30Fps);
        Assert.Equal(6, read.BuildJobs);
        Assert.Equal(160, read.VibrationStrength);
        Assert.False(read.AudioPopFix);
        Assert.Equal("https://a https://b", read.AcceptedMicrosoftLicence);
        Assert.Equal("ru", read.Language);
        Assert.Equal(@"D:\FM4 Saves", read.SavesFolder);
        Assert.Contains("toolchain_source = \"VisualStudio\"", File.ReadAllText(path));
        read.UseVisualStudioInstaller = false;
        read.Save();
        Assert.Contains("toolchain_source = \"Feed\"", File.ReadAllText(path));
    }

    [Fact]
    public void Clears_a_text_set_to_null()
    {
        using var temp = new TempDir();
        var path = Path.Combine(temp.Path, "launcher.toml");
        var settings = LauncherSettings.Load(path);
        settings.ActiveProfile = "main";
        settings.PreviousVersion = "0.1.3";
        settings.CommandLineOptions = "--a=1";
        settings.Save();
        settings.ActiveProfile = null;
        settings.PreviousVersion = null;
        settings.CommandLineOptions = "";
        settings.Save();
        var read = LauncherSettings.Load(path);
        Assert.Null(read.ActiveProfile);
        Assert.Null(read.PreviousVersion);
        Assert.DoesNotContain("active_profile", File.ReadAllText(path));
        Assert.DoesNotContain("command_line_options", File.ReadAllText(path));
    }

    [Fact]
    public void A_build_job_count_out_of_range_reads_as_automatic()
    {
        using var temp = new TempDir();
        var settings = LauncherSettings.Load(temp.File("launcher.toml", "build_jobs = 99\n"u8.ToArray()));
        Assert.Equal(0, settings.BuildJobs);
    }

    [Theory]
    [InlineData("vibration_strength = 201\n")]
    [InlineData("vibration_strength = -1\n")]
    [InlineData("vibration_strength = \"strong\"\n")]
    public void A_vibration_strength_out_of_range_reads_as_the_games_own(string written)
    {
        using var temp = new TempDir();
        var settings = LauncherSettings.Load(temp.File("launcher.toml", System.Text.Encoding.UTF8.GetBytes(written)));
        Assert.Equal(100, settings.VibrationStrength);
    }

    [Fact]
    public void A_language_the_game_does_not_offer_reads_as_english()
    {
        using var temp = new TempDir();
        var settings = LauncherSettings.Load(temp.File("launcher.toml", "language = \"sv\"\n"u8.ToArray()));
        Assert.Equal("en-US", settings.Language);
    }

    [Fact]
    public void Keeps_keys_it_does_not_know()
    {
        using var temp = new TempDir();
        var path = temp.File("launcher.toml", "future_key = 3\n"u8.ToArray());
        var settings = LauncherSettings.Load(path);
        settings.Compat = true;
        settings.Save();
        Assert.StartsWith("future_key = 3\n", File.ReadAllText(path));
    }
    [Theory]
    [InlineData(true)]
    [InlineData(false)]
    public void The_legacy_title_preference_is_preserved_and_migrated_before_play(bool enabled)
    {
        using var temp = new TempDir();
        var path = Path.Combine(temp.Path, "launcher.toml");
        File.WriteAllText(path, $"skip_title_screen = {enabled.ToString().ToLowerInvariant()}\n");
        var settings = LauncherSettings.Load(path);
        Assert.Equal(enabled, settings.SkipTitleScreen);
        settings.SaveSkipTitleScreen();
        var gameplay = TomlFile.Load(Path.Combine(temp.Path, "gameplay.toml"));
        Assert.Equal(enabled ? "true" : null, gameplay.Get("fm4_skip_title_screen"));
        Assert.Equal(enabled, LauncherSettings.Load(path).SkipTitleScreen);
    }

    [Theory]
    [InlineData(true)]
    [InlineData(false)]
    public void Shared_title_preference_wins_over_the_legacy_switch(bool enabled)
    {
        using var temp = new TempDir();
        var path = Path.Combine(temp.Path, "launcher.toml");
        File.WriteAllText(path, $"skip_title_screen = {(!enabled).ToString().ToLowerInvariant()}\n");
        File.WriteAllText(Path.Combine(temp.Path, "gameplay.toml"), $"fm4_skip_title_screen = {enabled.ToString().ToLowerInvariant()}\n");
        Assert.Equal(enabled, LauncherSettings.Load(path).SkipTitleScreen);
    }

    [Fact]
    public void Game_changes_refresh_in_both_directions_and_survive_unrelated_launcher_saves()
    {
        using var temp = new TempDir();
        var path = Path.Combine(temp.Path, "launcher.toml");
        var gameplayPath = Path.Combine(temp.Path, "gameplay.toml");
        var settings = LauncherSettings.Load(path);
        settings.SkipTitleScreen = true;
        settings.Save();
        Assert.Equal("true", TomlFile.Load(gameplayPath).Get("fm4_skip_title_screen"));
        File.WriteAllText(gameplayPath, "fm4_skip_title_screen = false\nfm4_quick_race_laps = 12\n");
        settings.ShowFps = true;
        settings.Save();
        Assert.False(settings.SkipTitleScreen);
        Assert.Equal("false", TomlFile.Load(gameplayPath).Get("fm4_skip_title_screen"));
        Assert.Equal("12", TomlFile.Load(gameplayPath).Get("fm4_quick_race_laps"));
        File.WriteAllText(gameplayPath, "fm4_skip_title_screen = true\nfm4_quick_race_laps = 12\n");
        settings.RefreshSkipTitleScreen();
        Assert.True(settings.SkipTitleScreen);
        settings.SkipTitleScreen = false;
        settings.Save();
        Assert.Equal("false", TomlFile.Load(gameplayPath).Get("fm4_skip_title_screen"));
        Assert.Equal("12", TomlFile.Load(gameplayPath).Get("fm4_quick_race_laps"));
        Assert.False(LauncherSettings.Load(path).SkipTitleScreen);
    }

    [Fact]
    public void A_title_launch_override_is_not_written_to_the_shared_preference()
    {
        using var temp = new TempDir();
        var path = Path.Combine(temp.Path, "launcher.toml");
        var settings = LauncherSettings.Load(path);
        settings.SkipTitleScreen = true;
        settings.CommandLineOptions = "--fm4_skip_title_screen=false";
        settings.Save();
        Assert.Equal("true", TomlFile.Load(Path.Combine(temp.Path, "gameplay.toml")).Get("fm4_skip_title_screen"));
        Assert.True(LauncherSettings.Load(path).SkipTitleScreen);
        settings.CommandLineOptions = "";
        settings.Save();
        Assert.True(LauncherSettings.Load(path).SkipTitleScreen);
    }
}
