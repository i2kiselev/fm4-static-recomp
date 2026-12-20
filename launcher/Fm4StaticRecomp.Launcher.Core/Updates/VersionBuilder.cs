// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
using Fm4StaticRecomp.Launcher.Core.Install;
using Fm4StaticRecomp.Launcher.Core.Setup;

namespace Fm4StaticRecomp.Launcher.Core.Updates;

public sealed class VersionBuilder(InstallLayout layout, VersionStore versions, SetupState state, IBuildRunner runner)
{
    // Builds a version in its own source folder from a fresh build folder (spec 13: a copied
    // build tree cannot build incrementally); the active version stays as it is until this
    // one has built.
    public async Task<SetupFailure?> BuildVersionAsync(SetupRequest request, string payloadZip, IProgress<SetupEvent> progress,
        Action<string> logLine, CancellationToken cancellation, string? expectedHash = null)
    {
        var hash = await versions.ExtractPayloadAsync(payloadZip, request.Version, cancellation, expectedHash);
        if (!File.Exists(layout.SetupScript(request.Version)))
            return new SetupFailure($"The source of version {request.Version} has no {Path.GetFileName(layout.SetupScript(request.Version))}.", "tools", 1, [],
                "Download the release zip again.", null, layout.SetupLogs(request.Version));
        // A previous launch may have saved the build and stopped before saving the active version.
        if (!versions.Completed(request.Version, hash, state))
        {
            var failure = await runner.BuildAsync(request, progress, logLine, cancellation);
            if (failure is not null) return failure;
            cancellation.ThrowIfCancellationRequested();
            if (!File.Exists(layout.GameExecutable(request.Version)))
                return new SetupFailure("The build finished without the game executable.", "build", 1, [],
                    "Check your antivirus history and try again.", null, layout.SetupLogs(request.Version));
            versions.RecordBuild(request.Version, hash);
            state.BuiltVersions.Add(request.Version);
        }
        cancellation.ThrowIfCancellationRequested();
        state.Save();
        versions.Activate(request.Version);
        foreach (var folder in await Task.Run(versions.Prune, CancellationToken.None))
            logLine($"{folder} could not be deleted; it is removed after the next update.");
        return null;
    }
}
