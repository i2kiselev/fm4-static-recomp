# Copyright (c) 2026, i2kiselev
# BSD 3-Clause License: see LICENSE in the repository root.
"""Setup's shader-cache step for the macOS and Linux setup scripts (Write-Fm4ShaderCache in
tools/release-common.ps1 on Windows)."""
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[1]


def build(command, game_root, cache_root, log):
    """Run the built game in its tool mode: the shipped shader list's shaders, taken from `game_root`,
    and their pipelines go into the cache under `cache_root`, and the next launch compiles them
    before the title. Returns the game's result line, or why there is none: without the cache the
    game compiles shaders while the player races, so this step cannot fail a setup."""
    cache_root, log = Path(cache_root), Path(log)
    try:
        (cache_root / 'tool-user').mkdir(parents=True, exist_ok=True)
        log.parent.mkdir(parents=True, exist_ok=True)
        with log.open('w') as out:
            result = subprocess.run(
                [str(argument) for argument in (
                    *command, f'--game_data_root={game_root}', f'--fm4_build_shader_cache={cache_root}/shaders/shareable',
                    f'--fm4_shader_list_dir={ROOT}/config/shaders', f'--user_data_root={cache_root}/tool-user',
                    f'--cache_root={cache_root}', f'--log_file={log}')],
                stdout=out, stderr=subprocess.STDOUT)
    except OSError as error:
        return f'Could not start {Path(str(command[0])).name} ({error}). The game will compile shaders while you play.'
    line = None
    if result.returncode == 0:
        line = next((text.split('] Shader cache: ', 1)[1]
                     for text in reversed(log.read_text(errors='replace').splitlines()) if '] Shader cache: ' in text),
                    None)
    return line or (f'The shader cache was not written (exit code {result.returncode}). '
                    'The game will compile shaders while you play.')
