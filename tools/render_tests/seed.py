# Copyright (c) 2026, i2kiselev
# BSD 3-Clause License: see LICENSE in the repository root.
"""Seeds: a pinned copy of the player's save with a shader cache built from the disc, and the
per-run copies the game plays on.

The content packages (Disc 2, DLC: gigabytes) are read-only in the seed and hard-linked into
each run, so a run costs no copy of them and a game that tried to write one would fail rather
than change the seed. Everything else is copied.
"""
import ctypes
from ctypes import wintypes
import hashlib
import json
import os
import shutil
import stat
import subprocess
from datetime import datetime
from pathlib import Path

from . import game

PROJECT = Path(__file__).resolve().parents[2]
LOCAL = PROJECT / ".local"
SEEDS = LOCAL / "render-tests" / "seeds"
BUILD = PROJECT / "out" / "build" / "win-amd64-release"
GAME_ROOT = PROJECT.parent / "extracted" / "fm4"
CONTENT = Path("user/0000000000000000/4D530910/00000002")
PIPELINE_LIST = PROJECT / "config" / "shaders" / "4D530910.fbo.vk.xpso"


def sdk_root():
    """As Resolve-Fm4SdkRoot (tools/release-common.ps1), without its payload fallback."""
    if os.environ.get("FM4_SDK_ROOT"):
        return Path(os.environ["FM4_SDK_ROOT"]).resolve()
    submodule = PROJECT / "thirdparty" / "shiftglue-sdk"
    if (submodule / "CMakeLists.txt").exists():
        return submodule
    return (PROJECT.parent / "pinyon-shift" / "thirdparty" / "shiftglue-sdk").resolve()


def copy_player_state(player_state, seed_dir):
    """Copies the save (user) into <seed>\\state; no graphics.toml, so runs play at the built-in
    defaults the reference counters were measured with. Returns the seed's state folder."""
    seed_dir = Path(seed_dir)
    if seed_dir.exists():
        raise FileExistsError(f"seed {seed_dir} exists; seeds are never overwritten")
    state = seed_dir / "state"
    shutil.copytree(Path(player_state) / "user", state / "user")
    (state / "config").mkdir()
    for path in (state / CONTENT).rglob("*"):
        if path.is_file():
            path.chmod(stat.S_IREAD)
    return state


def _link_content(source, target, relative, content_root):
    payload = source
    if content_root is not None:
        payload = content_root / relative.relative_to(CONTENT)
        if payload.resolve(strict=True) != payload:
            raise ValueError(f"redirected content: {payload}")
        if not payload.samefile(source):
            with payload.open("rb") as left, source.open("rb") as right:
                digest = hashlib.file_digest(left, "sha256").digest()
                if digest != hashlib.file_digest(right, "sha256").digest():
                    raise ValueError(f"content mismatch: {payload}")
    if payload.stat().st_mode & (stat.S_IWUSR | stat.S_IWGRP | stat.S_IWOTH):
        raise ValueError(f"writable content: {payload}")
    os.link(payload, target)


def _redirected(info):
    attributes = getattr(info, "st_file_attributes", 0)
    return stat.S_ISLNK(info.st_mode) or attributes & stat.FILE_ATTRIBUTE_REPARSE_POINT


def _copy_run(source, target, relative, content_root):
    for path in (source / relative).iterdir():
        name = relative / path.name
        dest = target / name
        info = path.lstat()
        if _redirected(info):
            raise ValueError(f"redirected seed entry: {path}")
        if stat.S_ISDIR(info.st_mode):
            dest.mkdir()
            _copy_run(source, target, name, content_root)
        elif name.is_relative_to(CONTENT):
            _link_content(path, dest, name, content_root)
        else:
            shutil.copy2(path, dest)
            if not info.st_mode & stat.S_IWUSR:
                dest.chmod(info.st_mode | stat.S_IWUSR)


def _run_state(run_dir, seed_dir):
    source = (Path(seed_dir) / "state").resolve()
    target = Path(os.path.abspath(run_dir)) / "state"
    for path in (*reversed(target.parents), target):
        try:
            info = path.lstat()
        except FileNotFoundError:
            break
        if _redirected(info):
            raise ValueError(f"redirected run path: {path}")
    target = target.resolve()
    if target.is_relative_to(source) or source.is_relative_to(target):
        raise ValueError(f"unsafe run state: {target}")
    return target


def prepare_run(seed_dir, run_dir, *, content_root=None):
    """Use the seed's package selection, optionally linking matching files from a reference."""
    source = Path(seed_dir) / "state"
    target = _run_state(run_dir, seed_dir)
    if content_root is not None:
        content_root = Path(content_root).resolve(strict=True)
    target.mkdir(parents=True)
    try:
        _copy_run(source, target, Path(), content_root)
    except BaseException:
        remove_run_state(run_dir, seed_dir)
        raise
    return target


if os.name == "nt":
    _kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    _kernel.CreateFileW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD, ctypes.c_void_p,
                                    wintypes.DWORD, wintypes.DWORD, wintypes.HANDLE]
    _kernel.CreateFileW.restype = wintypes.HANDLE
    _kernel.CloseHandle.argtypes = [wintypes.HANDLE]
    _kernel.SetFileInformationByHandle.argtypes = [
        wintypes.HANDLE, ctypes.c_int, ctypes.c_void_p, wintypes.DWORD]


def _remove_readonly(function, path, error):
    if os.name != "nt" or function is not os.unlink or not isinstance(error[1], PermissionError):
        raise error[1]

    # NTFS attributes belong to every hard link. Ignore read-only for this unlink only.
    DELETE, SHARE_ALL, OPEN_EXISTING, OPEN_REPARSE_POINT = 0x10000, 7, 3, 0x200000
    handle = _kernel.CreateFileW(path, DELETE, SHARE_ALL, None, OPEN_EXISTING, OPEN_REPARSE_POINT, None)
    if handle == wintypes.HANDLE(-1).value:
        raise ctypes.WinError(ctypes.get_last_error())
    try:
        FileDispositionInfoEx = 21
        flags = wintypes.DWORD(0x1 | 0x2 | 0x10)  # DELETE | POSIX | IGNORE_READONLY_ATTRIBUTE
        if not _kernel.SetFileInformationByHandle(handle, FileDispositionInfoEx, ctypes.byref(flags),
                                                 ctypes.sizeof(flags)):
            raise ctypes.WinError(ctypes.get_last_error())
    finally:
        _kernel.CloseHandle(handle)


def remove_run_state(run_dir, seed_dir):
    """Remove only the disposable state. Failed cleanup can be retried."""
    shutil.rmtree(_run_state(run_dir, seed_dir), onerror=_remove_readonly)


def build_shader_cache(state, log_path):
    """setup.ps1's shader step (release-common.ps1 Write-Fm4ShaderCache) on the seed's state."""
    def quote(value):
        return "'" + str(value).replace("'", "''") + "'"
    command = (f". {quote(PROJECT / 'tools' / 'release-common.ps1')}; Write-Fm4ShaderCache "
               f"-ExecutableDirectory {quote(BUILD)} -GameRoot {quote(GAME_ROOT)} "
               f"-StateRoot {quote(state)} -LogPath {quote(log_path)}")
    result = subprocess.run(["pwsh", "-NoProfile", "-Command", command], capture_output=True,
                            text=True)
    if result.returncode:
        raise RuntimeError(f"shader cache build failed: {result.stderr.strip() or result.stdout}")
    return result.stdout.strip().splitlines()[-1]


def make_seed(name, player_state=LOCAL / "state", seeds_root=SEEDS):
    """Reads the player's state (never writes it) into a new seed and builds its shader cache."""
    player_state = Path(player_state).resolve()
    marker = (str(player_state) + "\\").lower()
    if any(line and marker in line.lower() for _, line in game._game_processes()):
        raise RuntimeError(f"the player's game is running on {player_state}; close it first")
    seed_dir = Path(seeds_root) / name
    state = copy_player_state(player_state, seed_dir)
    cache = build_shader_cache(state, seed_dir / "shader-cache.log")
    executable = BUILD / "fm4_static_recomp.exe"
    (seed_dir / "seed.json").write_text(json.dumps({
        "name": name,
        "created": datetime.now().isoformat(timespec="seconds"),
        "player_state": str(player_state),
        "executable": str(executable),
        "executable_sha256": hashlib.sha256(executable.read_bytes()).hexdigest(),
        "shader_cache": cache,
    }, indent=2), encoding="utf-8")
    return seed_dir


SHAREABLE = Path("cache") / "shaders" / "shareable"


def warm_from(seed_dir, run_dir):
    """Takes a run's shader cache into the seed: the disc-built one lacks the pipelines of
    tracks the save never raced, which the game adds as it makes them."""
    seed_dir, run_dir = Path(seed_dir), Path(run_dir)
    target = seed_dir / "state" / SHAREABLE
    target.mkdir(parents=True, exist_ok=True)
    copied = []
    for path in sorted((run_dir / "state" / SHAREABLE).iterdir()):
        shutil.copy2(path, target / path.name)
        copied.append(f"{path.name} {path.stat().st_size}")
    record = seed_dir / "seed.json"
    info = json.loads(record.read_text(encoding="utf-8"))
    info.setdefault("warmed_from", []).append({"run": run_dir.name, "files": copied})
    record.write_text(json.dumps(info, indent=2), encoding="utf-8")
