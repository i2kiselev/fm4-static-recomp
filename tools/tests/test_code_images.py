# Copyright (c) 2026, i2kiselev
# BSD 3-Clause License: see LICENSE in the repository root.
import importlib.util
import json
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import code_images as ci  # noqa: E402
import release_analysis  # noqa: E402


class FakeXex:
    def __init__(self, base, words):
        self.base = base
        self.data = b"".join(w.to_bytes(4, "big") for w in words)
        self.pdata = []

    def read(self, address, size):
        offset = address - self.base
        return self.data[offset:offset + size]


class NormaliseTest(unittest.TestCase):
    def test_an_address_built_by_lis_is_masked(self):
        # lis r11, 0x82DC; addi r3, r11, 0x3750
        xex = FakeXex(0x82000000, [0x3D6082DC, 0x386B3750])
        self.assertEqual(ci.normalise(xex, 0x82000000, 8), [0x3D600000, 0x386B0000])

    def test_a_field_of_a_loaded_pointer_is_kept(self):
        # lis r11, 0x82DC; lwz r11, 0x3750(r11); lwz r3, 0x40(r11): 0x40 is a struct offset,
        # which a changed class layout moves.
        xex = FakeXex(0x82000000, [0x3D6082DC, 0x816B3750, 0x806B0040])
        self.assertEqual(ci.normalise(xex, 0x82000000, 12), [0x3D600000, 0x816B0000, 0x806B0040])

    def test_a_store_keeps_its_base_an_address(self):
        # lis r11, 0x82DC; stw r3, 0x3750(r11); stw r4, 0x3754(r11)
        xex = FakeXex(0x82000000, [0x3D6082DC, 0x906B3750, 0x908B3754])
        self.assertEqual(ci.normalise(xex, 0x82000000, 12), [0x3D600000, 0x906B0000, 0x908B0000])


class ResolvedAnalysisTest(unittest.TestCase):
    def test_exact_fma_functions_are_collected_and_ported(self):
        text = "exact_single_fma_functions = [0x82B56430, 0x82B5CCF0]\n"
        self.assertEqual(ci.analysis_addresses({"exact_single_fma_functions": [0x82B56430, 0x82B5CCF0]}),
                         [("exact_single_fma_functions", 0x82B56430), ("exact_single_fma_functions", 0x82B5CCF0)])
        self.assertEqual(release_analysis.rewrite_addresses(text, {0x82B56430: 0x82B60A20, 0x82B5CCF0: 0x82B672E0}),
                         "exact_single_fma_functions = [0x82B60A20, 0x82B672E0]\n")

    def test_hex_addresses_move(self):
        text = "setjmp_address = 0x82762EC0  # 0x82762EC0 stays in the comment\n"
        resolved = release_analysis.rewrite_addresses(text, {0x82762EC0: 0x82768B30})
        self.assertEqual(resolved, "setjmp_address = 0x82768B30  # 0x82762EC0 stays in the comment\n")

    def test_an_address_the_rewrite_cannot_see_stops_it(self):
        # The same address in decimal: collected as an address, but no hex literal to move.
        text = "setjmp_address = 2188783296\n"
        with self.assertRaises(SystemExit):
            release_analysis.rewrite_addresses(text, {0x82762EC0: 0x82768B30})

    def test_an_address_without_a_port_stops_it(self):
        with self.assertRaises(SystemExit):
            release_analysis.rewrite_addresses("longjmp_address = 0x82762A90\n", {})


class EssentialsTest(unittest.TestCase):
    def test_essentials_uses_rev1_code(self):
        sha = "7A216B00C048C8DC11AAAF1519972CDEA3ED3D669B8CFF7D4BCC6F2E82CD186A"
        self.assertIn(sha, ci.executable_hashes("rev1"))
        self.assertNotIn(sha, ci.executable_hashes("1.0"))


class ModReleaseTest(unittest.TestCase):
    def test_the_mod_xex_is_a_1_0_code_source(self):
        mods = [r for r in ci.releases() if r.get("mod")]
        self.assertEqual(len(mods), 1)
        self.assertEqual({k: v for k, v in mods[0].items() if k != "files"},
                         {"name": "Project Forza Plus 4 1.3", "media_id": "633772A0", "code_image": "1.0", "mod": True})
        sha = "FEA11E87FF8434E51ED8E683023EA17281DEC02A5ED8FA226B1C73726CF15128"
        self.assertEqual(mods[0]["files"], [{"path": "default.xex", "size": 16068608, "sha256": sha}])
        self.assertIn(sha, ci.executable_hashes("1.0"))


class DiscManifestTest(unittest.TestCase):
    def regenerate(self, base):
        spec = importlib.util.spec_from_file_location("make_disc_manifest", ci.ROOT / "tools/make-disc-manifest.py")
        tool = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(tool)
        with tempfile.TemporaryDirectory() as temp:
            temp = Path(temp)
            (temp / "disc2").mkdir()
            out = temp / "out.json"
            source = temp / "base.json"
            source.write_text(json.dumps(base), encoding="utf-8")
            args = ["make-disc-manifest.py", "--base", str(source), str(temp / "disc2"), str(out)]
            with mock.patch.object(sys, "argv", args):
                tool.main()
            return json.loads(out.read_text(encoding="utf-8"))["disc1"]

    def test_regeneration_preserves_every_release_including_the_mod(self):
        base = json.loads(ci.DISCS.read_text(encoding="utf-8"))
        self.assertEqual(self.regenerate(base), base["disc1"])

    def test_retail_disc_with_an_essentials_marker_is_rejected(self):
        base = json.loads(ci.DISCS.read_text(encoding="utf-8"))
        releases = base["disc1"]["releases"]
        retail = next(r for r in releases if r["media_id"] == "42C67824")
        essentials = next(r for r in releases if r["media_id"] == "667CF577")
        marker = next(f for f in essentials["files"] if f["path"] == "Media/1.sku")
        retail["files"].append(marker | {"path": "MEDIA/1.Sku"})
        with self.assertRaisesRegex(SystemExit, "Rev 1 Europe unexpectedly contains MEDIA/1[.]Sku"):
            self.regenerate(base)

    def test_essentials_requires_its_marker_and_the_usual_rev1_files(self):
        for path in ("Media/1.sku", "Media/tracks/LeMans/patch_bin.zip"):
            with self.subTest(path=path):
                base = json.loads(ci.DISCS.read_text(encoding="utf-8"))
                disc = next(r for r in base["disc1"]["releases"] if r["media_id"] == "667CF577")
                disc["files"] = [f for f in disc["files"] if f["path"] != path]
                with self.assertRaisesRegex(SystemExit, "Essentials Edition .* lacks 1 files"):
                    self.regenerate(base)


if __name__ == "__main__":
    unittest.main()
