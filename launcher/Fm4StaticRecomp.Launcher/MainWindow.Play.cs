// Portions copyright (c) 2026, Pinyon Shift contributors (BSD 3-Clause: see THIRD_PARTY_NOTICES.md).
// Copyright (c) 2026, i2kiselev (BSD 3-Clause: see LICENSE in the repository root).
// Adapted from Pinyon Shift's launcher (launcher/PinyonShift.Launcher.Desktop, BSD-3-Clause; see THIRD_PARTY_NOTICES.md).
using System.ComponentModel;
using Fm4StaticRecomp.Launcher.Core.Profiles;

namespace Fm4StaticRecomp.Launcher;

// Play and what the game's exit means.
public partial class MainWindow
{
    // Exit codes of a normal quit (the game's own Quit and the window's close button).
    private static readonly HashSet<int> NormalExitCodes = [0];

    // The resolution the next start uses, under the headline.
    private void UpdateSummary()
    {
        var scale = 1;
        try
        {
            if (_host?.Graphics() is { } graphics && int.TryParse(graphics.Value("resolution_scale"), out var value)) scale = value;
        }
        catch (Exception error) when (error is IOException or InvalidDataException or System.Text.Json.JsonException or KeyNotFoundException) { }
        Subhead.Text = $"Vulkan · {scale}× ({1280 * scale} × {720 * scale}) · F6 opens settings in game";
    }

    private async Task PlayAsync(Profile? chosen = null)
    {
        if (_host is not { } host || !await ConfirmPendingSettingsAsync()) return;
        if ((chosen ?? SelectedProfile) is not { } profile || !await AcceptModeAsync(host, profile)) return;
        _settingsLoaded = false;
        StatusText.Text = "";
        ShowMode(Mode.Playing);
        var session = new GameSession(host);
        int exitCode;
        try
        {
            await _probeShutdown;
            // A profile imported or moved in since the start is repaired before it plays.
            foreach (var line in await Task.Run(host.Profiles.RepairXeniaImports)) AppendLog(line);
            profile = host.Profiles.Get(profile.Id);
            AppendLog($"Starting version {host.Settings.ActiveVersion} on profile {profile.Name}.");
            if (host.Settings.CommandLineOptions.Length > 0) AppendLog($"Command-line options: {host.Settings.CommandLineOptions}");
            if (profile.ImportWarning is { } warning) AppendLog($"Profile {profile.Name} was imported past a warning: {warning}.");
            exitCode = await session.RunAsync(profile);
        }
        catch (Exception error) when (error is Win32Exception or IOException or UnauthorizedAccessException or InvalidOperationException)
        {
            OpenSkippedWindow();
            ShowFailure("THE GAME DID NOT START", error.Message);
            return;
        }
        AppendLog($"The game exited with code 0x{exitCode:X8}.");
        ReloadProfiles();
        if (NormalExitCodes.Contains(exitCode))
        {
            if (_skip is not null)
            {
                ExitSkippedLauncher();
                return;
            }
            ShowMode(Mode.Ready);
            return;
        }
        OpenSkippedWindow();
        await OfferCrashReportAsync(session, exitCode);
    }

    private async Task<bool> ConfirmPendingSettingsAsync()
    {
        if (_wheelGuide is not null)
        {
            await Dialog.AskAsync(this, "WHEEL SET-UP", "Finish wheel set-up or press CANCEL on the WHEEL page before playing.", "OK");
            return false;
        }

        var pending = new List<string>();
        if (SettingsUnsaved()) pending.Add("GRAPHICS / SETTINGS");
        if (_controls?.Changed == true) pending.Add("CONTROLS");
        if (_wheel?.Changed == true) pending.Add("WHEEL");
        if (pending.Count == 0) return true;
        if (await Dialog.AskAsync(this, "UNSAVED CHANGES",
                $"Save changes in {string.Join(", ", pending)} before starting the game?", "SAVE AND PLAY", "CANCEL") != "SAVE AND PLAY")
            return false;

        if (_wheel?.Changed == true && !SaveWheel())
            await Dialog.AskAsync(this, "WHEEL", _wheelStatus?.Text ?? "Could not save wheel settings.", "OK");
        else if (_controls?.Changed == true && !SaveControls())
            await Dialog.AskAsync(this, "CONTROLS", _controlsStatus?.Text ?? "Could not save controls.", "OK");
        else if (SettingsUnsaved() && !await SaveSettingsAsync())
            await Dialog.AskAsync(this, "SETTINGS", _settingsStatus?.Text ?? "Could not save settings.", "OK");
        else return true;
        return false;
    }

    // A Project Forza Plus 4 career started under another mode: warned once per change. A profile
    // of unknown mode (an imported save) takes the current one silently, as does a Harder AI change.
    private async Task<bool> AcceptModeAsync(LauncherHost host, Profile profile)
    {
        if (host.Setup.Game != ProfileStore.Pfp4 || host.Setup.Pfp4Mode is not { } mode) return true;
        var harderAi = host.Setup.Pfp4HarderAi;
        if (profile.Pfp4Mode == mode && profile.Pfp4HarderAi == harderAi) return true;
        if (ProfileStore.ModeWarning(profile, mode) is { } warning)
        {
            OpenSkippedWindow();
            if (await Dialog.AskAsync(this, "ANOTHER CAREER MODE", warning, "CONTINUE", "CANCEL") != "CONTINUE") return false;
        }
        try
        {
            host.Profiles.RecordMode(profile.Id, mode, harderAi);
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            OpenSkippedWindow();
            await Dialog.AskAsync(this, "PROFILE", error.Message, "OK");
            return false;
        }
        return true;
    }
}
