# Copyright (c) 2026, i2kiselev
# BSD 3-Clause License: see LICENSE in the repository root.
import os
import stat
import tempfile
import unittest
from unittest import mock
from pathlib import Path

from render_tests import seed

PROFILE = Path("user") / "B13EBABEBABEBABE" / "4D530910" / "00000001" / "ForzaProfile" / "ForzaProfile"
CONTENT = Path("user") / "0000000000000000" / "4D530910" / "00000002" / "pack" / "Media" / "a.zip"
HEADER = Path("user/0000000000000000/4D530910/Headers/00000002/pack.header")
CACHE = Path("cache") / "shaders" / "shareable" / "4D530910.xpso"


class SeedTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)
        self.player = self.root / "state"
        for relative, content in ((PROFILE, b"profile"), (CONTENT, b"content"),
                                  (Path("config") / "graphics.toml", b"resolution_scale = 3\n")):
            (self.player / relative).parent.mkdir(parents=True, exist_ok=True)
            (self.player / relative).write_bytes(content)
        self.seeds = self.root / "seeds"

    def tearDown(self):
        for path in self.root.rglob("*"):
            if path.is_file():
                os.chmod(path, stat.S_IWRITE | stat.S_IREAD)
        self.temp.cleanup()

    def copy_seed(self):
        return seed.copy_player_state(self.player, self.seeds / "s1")

    def test_make_seed_refuses_existing(self):
        (self.seeds / "s1").mkdir(parents=True)
        with self.assertRaisesRegex(FileExistsError, "s1"):
            self.copy_seed()

    def test_seed_takes_the_save_not_the_graphics_settings(self):
        state = self.copy_seed()
        self.assertEqual((state / PROFILE).read_bytes(), b"profile")
        self.assertEqual((state / CONTENT).read_bytes(), b"content")
        self.assertFalse((state / "config" / "graphics.toml").exists())

    def test_prepare_run_never_touches_seed_or_player_state(self):
        seed_state = self.copy_seed()
        (seed_state / CACHE).parent.mkdir(parents=True)
        (seed_state / CACHE).write_bytes(b"pipelines")
        run = self.root / "runs" / "r1"
        seed.prepare_run(seed_state.parent, run)
        (run / "state" / PROFILE).write_bytes(b"changed")
        (run / "state" / CACHE).write_bytes(b"changed")
        with self.assertRaises(PermissionError):
            (run / "state" / CONTENT).write_bytes(b"changed")
        self.assertEqual((seed_state / PROFILE).read_bytes(), b"profile")
        self.assertEqual((seed_state / CACHE).read_bytes(), b"pipelines")
        self.assertEqual((seed_state / CONTENT).read_bytes(), b"content")
        self.assertEqual((self.player / PROFILE).read_bytes(), b"profile")
        self.assertEqual((self.player / CONTENT).read_bytes(), b"content")

    def test_remove_run_state_keeps_the_seed(self):
        seed_state = self.copy_seed()
        run = self.root / "runs" / "r1"
        seed.prepare_run(seed_state.parent, run)
        seed.remove_run_state(run, seed_state.parent)
        self.assertFalse((run / "state").exists())
        self.assertEqual((seed_state / CONTENT).read_bytes(), b"content")
        self.assertFalse(os.access(seed_state / CONTENT, os.W_OK))

    def test_legacy_headers_and_saves_are_private_and_writable(self):
        state = self.copy_seed()
        header = state / HEADER
        header.parent.mkdir(parents=True)
        header.write_bytes(b"old")
        header.chmod(stat.S_IREAD)
        first = seed.prepare_run(state.parent, self.root / "one")
        second = seed.prepare_run(state.parent, self.root / "two")
        self.assertTrue((first / CONTENT).samefile(second / CONTENT))
        self.assertFalse((first / HEADER).samefile(header))
        (first / HEADER).write_bytes(b"licensed")
        (first / PROFILE).write_bytes(b"saved")
        for other in (state, second):
            self.assertEqual((other / HEADER).read_bytes(), b"old")
            self.assertEqual((other / PROFILE).read_bytes(), b"profile")
        self.assertFalse(os.access(header, os.W_OK))

    def test_new_seed_only_protects_payloads(self):
        header = self.player / HEADER
        header.parent.mkdir(parents=True)
        header.write_bytes(b"header")
        state = self.copy_seed()
        self.assertTrue(os.access(state / HEADER, os.W_OK))
        self.assertFalse(os.access(state / CONTENT, os.W_OK))

    def test_selected_reference_must_match_and_be_protected(self):
        state = self.copy_seed()
        run = self.root / "run"
        root = self.root / "reference"
        payload = root / "pack/Media/a.zip"
        payload.parent.mkdir(parents=True)
        payload.write_bytes(b"changed")
        payload.chmod(stat.S_IREAD)
        with self.assertRaisesRegex(ValueError, "mismatch"):
            seed.prepare_run(state.parent, run, content_root=root)
        payload.chmod(stat.S_IREAD | stat.S_IWRITE)
        payload.write_bytes(b"content")
        with self.assertRaisesRegex(ValueError, "writable"):
            seed.prepare_run(state.parent, run, content_root=root)
        payload.chmod(stat.S_IREAD)
        target = seed.prepare_run(state.parent, run, content_root=root)
        self.assertTrue((target / CONTENT).samefile(payload))
        seed.remove_run_state(run, state.parent)
        self.assertFalse(os.access(payload, os.W_OK))

    def test_failed_setup_rolls_back_links_and_allows_retry(self):
        state = self.copy_seed()
        run = self.root / "run"
        link = os.link

        def fail_after_link(src, dst):
            link(src, dst)
            raise OSError("interrupted")

        with mock.patch.object(os, "link", fail_after_link):
            with self.assertRaisesRegex(OSError, "interrupted"):
                seed.prepare_run(state.parent, run)
        self.assertFalse((run / "state").exists())
        self.assertFalse(os.access(state / CONTENT, os.W_OK))
        seed.prepare_run(state.parent, run)

    def test_cleanup_never_changes_protection_even_if_interrupted(self):
        state = self.copy_seed()
        run = self.root / "run"
        seed.prepare_run(state.parent, run)
        other = seed.prepare_run(state.parent, self.root / "other")
        with mock.patch.object(os, "chmod", side_effect=AssertionError("changed protection")):
            with mock.patch.object(os, "unlink", side_effect=InterruptedError):
                with self.assertRaises(InterruptedError):
                    seed.remove_run_state(run, state.parent)
            seed.remove_run_state(run, state.parent)
        self.assertFalse(os.access(other / CONTENT, os.W_OK))
        self.assertTrue((other / CONTENT).samefile(state / CONTENT))

    def test_cleanup_refuses_seed(self):
        state = self.copy_seed()
        with self.assertRaises(ValueError):
            seed.remove_run_state(state.parent, state.parent)
        self.assertEqual((state / CONTENT).read_bytes(), b"content")

    @unittest.skipUnless(os.name == "nt", "Windows junctions")
    def test_cleanup_refuses_redirected_run_and_state(self):
        import _winapi

        state = self.copy_seed()
        other = self.root / "other"
        sentinel = other / "state" / "keep"
        sentinel.parent.mkdir(parents=True)
        sentinel.touch()
        run = self.root / "run"
        for link, destination in ((run, other), (run / "state", other / "state")):
            link.parent.mkdir(exist_ok=True)
            _winapi.CreateJunction(str(destination), str(link))
            try:
                with self.assertRaises(ValueError):
                    seed.remove_run_state(run, state.parent)
                self.assertTrue(sentinel.exists())
            finally:
                link.rmdir()

    @unittest.skipUnless(os.name == "nt", "Windows junctions")
    def test_redirected_parent_cannot_create_or_remove_states(self):
        import _winapi

        state = self.copy_seed()
        kept = self.root / "kept"
        sentinel = kept / "trial/state/keep"
        sentinel.parent.mkdir(parents=True)
        sentinel.touch()
        runs = self.root / "runs"
        _winapi.CreateJunction(str(kept), str(runs))
        try:
            with self.assertRaises(ValueError):
                seed.remove_run_state(runs / "trial", state.parent)
            self.assertTrue(sentinel.exists())
            with self.assertRaises(ValueError):
                seed.prepare_run(state.parent, runs / "new")
            self.assertFalse((kept / "new").exists())
        finally:
            runs.rmdir()

    def test_no_dlc_does_not_acquire_reference_content(self):
        state = self.seeds / "empty/state"
        (state / PROFILE).parent.mkdir(parents=True)
        (state / PROFILE).write_bytes(b"profile")
        run = self.root / "run"
        target = seed.prepare_run(state.parent, run, content_root=self.player / CONTENT.parents[2])
        self.assertFalse((target / CONTENT).exists())
        seed.remove_run_state(run, state.parent)
        self.assertFalse(target.exists())

    def test_warm_from_copies_a_runs_grown_shader_cache(self):
        seed_state = self.copy_seed()
        (seed_state / CACHE).parent.mkdir(parents=True)
        (seed_state / CACHE).write_bytes(b"pipelines")
        (seed_state.parent / "seed.json").write_text("{}", encoding="utf-8")
        run = self.root / "runs" / "r1"
        seed.prepare_run(seed_state.parent, run)
        (run / "state" / CACHE).write_bytes(b"pipelines and more")
        (run / "state" / CACHE).with_name("4D530910.signs.xpso").write_bytes(b"s")
        seed.warm_from(seed_state.parent, run)
        self.assertEqual((seed_state / CACHE).read_bytes(), b"pipelines and more")
        self.assertTrue((seed_state / CACHE).with_name("4D530910.signs.xpso").exists())
        self.assertIn("r1", (seed_state.parent / "seed.json").read_text(encoding="utf-8"))

    def test_prepare_run_refuses_an_existing_run(self):
        seed_state = self.copy_seed()
        run = self.root / "runs" / "r1"
        (run / "state").mkdir(parents=True)
        with self.assertRaises(FileExistsError):
            seed.prepare_run(seed_state.parent, run)


if __name__ == "__main__":
    unittest.main()
