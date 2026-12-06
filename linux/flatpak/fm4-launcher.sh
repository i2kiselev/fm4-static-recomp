#!/bin/sh
# Copyright (c) 2026, i2kiselev
# BSD 3-Clause License: see LICENSE in the repository root.
# Starts the launcher inside the Flatpak (installed as /app/bin/fm4-launcher).
# The bundled clang comes first on PATH; .NET unpacks its native libraries into the app's cache,
# because the home folder is mounted read-only.
export PATH="/app/llvm/bin:$PATH"
export DOTNET_BUNDLE_EXTRACT_BASE_DIR="${XDG_CACHE_HOME:-$HOME/.cache}/dotnet-bundle"
exec /app/launcher/FM4StaticRecompLauncher "$@"
