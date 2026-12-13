# Copyright (c) 2026, i2kiselev
# BSD 3-Clause License: see LICENSE in the repository root.
import json
from pathlib import Path
import re
import sys


def matches(tag, version):
    base = 'v' + version
    if tag == base:
        return True
    if not tag.startswith(base + '-') or '-' in version:
        return False
    parts = tag[len(base) + 1:].split('.')
    return all(re.fullmatch(r'[0-9A-Za-z-]+', part) and
               not (part.isdigit() and len(part) > 1 and part.startswith('0')) for part in parts)


if __name__ == '__main__':
    version = json.loads(Path('config/release.json').read_text())['version']
    event, tag = sys.argv[1:]
    if event == 'push' and 'sdk' in json.loads(Path('config/macos-toolchain.json').read_text()):
        sys.exit('Release requires the approved shared SDK pin')
    if event == 'push' and not matches(tag, version):
        sys.exit(f'Expected v{version} or v{version}-<prerelease>, got {tag}')
