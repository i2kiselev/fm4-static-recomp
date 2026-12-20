# Copyright (c) 2026, i2kiselev
# BSD 3-Clause License: see LICENSE in the repository root.
"""The shader-cache step of the Mac and Linux setup scripts, run against a stub game."""
import importlib.util
import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import shader_cache

# A stand-in for the game in its tool mode: writes the arguments it was given to its log, then the
# game's result line, or exits with the code in its own file name (fails-3.py).
STUB = '''
import json, pathlib, sys
log = next(a.split('=', 1)[1] for a in sys.argv if a.startswith('--log_file='))
lines = ['[00:00:00.000] args: ' + json.dumps(sys.argv[1:])]
if '-3' not in pathlib.Path(sys.argv[0]).name:
    lines.append('[00:00:00.001] Shader cache: 2468 shaders, 1357 pipelines are ready to compile')
    lines.append('[00:00:00.002] All done')
pathlib.Path(log).write_text('\\n'.join(lines) + '\\n')
sys.exit(3 if '-3' in pathlib.Path(sys.argv[0]).name else 0)
'''


class ShaderCacheStepTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix='fm4-shader-cache-test-')
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        (self.root / 'game.py').write_text(STUB)
        (self.root / 'fails-3.py').write_text(STUB)
        self.cache = self.root / 'cache with spaces'
        self.log = self.root / 'logs' / 'shaders.log'

    def test_the_run_takes_setup_ps1_s_arguments_and_returns_the_game_s_result_line(self):
        line = shader_cache.build([sys.executable, self.root / 'game.py'], self.root / 'disc1', self.cache, self.log)
        self.assertEqual(line, '2468 shaders, 1357 pipelines are ready to compile')
        self.assertEqual(json.loads(self.log.read_text().splitlines()[0].split('args: ', 1)[1]), [
            f'--game_data_root={self.root / "disc1"}',
            f'--fm4_build_shader_cache={self.cache}/shaders/shareable',
            f'--fm4_shader_list_dir={shader_cache.ROOT}/config/shaders',
            f'--user_data_root={self.cache}/tool-user',
            f'--cache_root={self.cache}',
            f'--log_file={self.log}'])
        self.assertTrue((self.cache / 'tool-user').is_dir())

    def test_a_game_that_fails_leaves_the_shaders_to_the_first_races(self):
        line = shader_cache.build([sys.executable, self.root / 'fails-3.py'], self.root / 'disc1', self.cache, self.log)
        self.assertEqual(line, 'The shader cache was not written (exit code 3). The game will compile shaders while you play.')

    def test_a_game_that_cannot_start_leaves_the_shaders_to_the_first_races(self):
        line = shader_cache.build([self.root / 'no-such-game'], self.root / 'disc1', self.cache, self.log)
        self.assertIn('no-such-game', line)
        self.assertTrue(line.endswith('The game will compile shaders while you play.'))


    def test_both_setup_scripts_run_the_same_step(self):
        for script in ('tools/setup-macos.py', 'linux/setup-linux.py'):
            spec = importlib.util.spec_from_file_location('setup_script', shader_cache.ROOT / script)
            module = importlib.util.module_from_spec(spec)
            spec.loader.exec_module(module)
            self.assertIs(module.build_shader_cache, shader_cache.build, script)


if __name__ == '__main__':
    unittest.main()
