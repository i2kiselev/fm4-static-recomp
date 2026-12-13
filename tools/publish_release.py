# Copyright (c) 2026, i2kiselev
# BSD 3-Clause License: see LICENSE in the repository root.
"""Prepare a tag release from this Actions run's verified packages."""
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
from urllib.request import Request, urlopen
import zipfile

from tools.check_release_tag import matches

FLATPAK = 'FM4StaticRecomp.flatpak'
LINUX = 'FM4StaticRecomp-Launcher-linux-x64.tar.gz'
MAC = 'FM4StaticRecomp-Launcher-macos-arm64.zip'
WINDOWS = 'FM4StaticRecomp-Launcher.zip'
UPDATES = ('FM4StaticRecompLauncher.exe', 'fm4-static-recomp-source.zip')
SUMS = 'SHA256SUMS.txt'


def packages(root, preview):
    files = {}
    hashes = {}
    for name in (FLATPAK, LINUX, MAC, WINDOWS):
        path, = root.rglob(name)
        if not path.stat().st_size:
            raise ValueError(f'Empty package: {name}')
        with path.open('rb') as stream:
            hashes[name] = hashlib.file_digest(stream, 'sha256').hexdigest()
        if name in (FLATPAK, LINUX, MAC):
            if Path(f'{path}.sha256').read_text().strip() != f'{hashes[name]}  {name}':
                raise ValueError(f'Checksum mismatch: {name}')
        files[name] = path

    sums = (files[WINDOWS].parent / SUMS).read_text().splitlines()
    with zipfile.ZipFile(files[WINDOWS]) as archive:
        for name in UPDATES:
            with archive.open(name) as stream:
                digest = hashlib.file_digest(stream, 'sha256').hexdigest()
            if f'{digest.upper()}  {name}' not in sums:
                raise ValueError(f'Windows package mismatch: {name}')
            if not preview:
                files[name] = Path(archive.extract(name, root))
                hashes[name] = digest

    manifest = root / SUMS
    manifest.write_text(''.join(f'{hashes[name]}  {name}\n' for name in files), newline='\n')
    files[SUMS] = manifest
    hashes[SUMS] = hashlib.sha256(manifest.read_bytes()).hexdigest()
    return {name: (path, 'sha256:' + hashes[name]) for name, path in files.items()}


def previous(tag, releases):
    base = tag.split('-', 1)[0]
    series = re.sub(r'\.\d+$', '', tag)
    published = sorted((r for r in releases if not r['draft']),
                       key=lambda r: r['published_at'], reverse=True)
    for release in published:
        name = release['tag_name']
        if release['prerelease'] and name != tag and re.sub(r'\.\d+$', '', name) == series:
            return name
    for release in published:
        name = release['tag_name']
        if (not release['prerelease'] and re.fullmatch(r'v\d+\.\d+\.\d+', name)
                and tuple(map(int, name[1:].split('.'))) < tuple(map(int, base[1:].split('.')))):
            return name
    raise ValueError('No published preview or previous stable release to compare')


def notes(repo, tag, start):
    url = f'https://github.com/{repo}'
    log = subprocess.check_output(['git', 'log', '--reverse', '--format=%H %s',
                                   f'refs/tags/{start}..HEAD', '--'], encoding='utf-8')
    changes = []
    for line in log.splitlines():
        sha, subject = line.split(' ', 1)
        changes.append(f'- [{sha[:7]}]({url}/commit/{sha}) {subject}')
    bullets = '\n'.join(changes)
    return f"""Please back up your saves before testing this preview.

**The first start compiles shaders before the title screen with a progress bar.**
The time depends on your hardware and driver. Changes to the driver cache are saved every 10 seconds and at completion.

Previews are manual downloads. **CHECK FOR UPDATES** offers stable releases.

**New players should download FM4StaticRecomp-Launcher.zip.**

### Changes since {start}

{bullets}

[Full comparison]({url}/compare/{start}...{tag})

For help, see [Documentation]({url}/blob/main/README.md#documentation) and [Common problems]({url}/blob/main/guide/troubleshooting.md). For other problems or suggestions, see [Reporting issues]({url}/blob/main/guide/reporting-issues.md).
"""


def api(endpoint, method='GET', *, data=None, upload=None):
    host = 'uploads' if upload else 'api'
    url = f"https://{host}.github.com/repos/{os.environ['GITHUB_REPOSITORY']}/{endpoint}"
    headers = {'Authorization': f"Bearer {os.environ['GH_TOKEN']}"}
    if upload:
        headers['Content-Type'] = 'application/octet-stream'
        body = upload.read_bytes()
    else:
        headers['Content-Type'] = 'application/json'
        body = json.dumps(data).encode() if data else None
    with urlopen(Request(url, body, headers, method=method), timeout=180) as response:
        return json.load(response)


def publish(repo, tag, sha, files):
    preview = '-' in tag
    releases = []
    page = 1
    while True:
        batch = api(f'releases?per_page=100&page={page}')
        releases.extend(batch)
        if len(batch) < 100:
            break
        page += 1
    existing = [r for r in releases if r['tag_name'] == tag]
    if any(not r['draft'] for r in existing):
        print(f'{tag} already published, leaving it untouched')
        return
    if api(f'commits/refs/tags/{tag}')['sha'] != sha:
        raise ValueError('Tag no longer points at this build')
    if existing:
        release, = existing
        if (release['author']['login'] != 'github-actions[bot]'
                or release['prerelease'] != preview or release['target_commitish'] != sha):
            raise ValueError('Conflicting draft')
    else:
        body = notes(repo, tag, previous(tag, releases)) if preview else ''
        release = api('releases', 'POST', data=dict(tag_name=tag, target_commitish=sha,
                      name=tag, draft=True, prerelease=preview, body=body))

    endpoint = f"releases/{release['id']}"
    expected = {name: digest for name, (_, digest) in files.items()}
    for asset in release['assets']:
        if asset['name'] not in expected or asset['digest'] != expected[asset['name']]:
            raise ValueError(f"Conflicting draft asset: {asset['name']}")
    present = {a['name'] for a in release['assets']}
    for name, (path, _) in files.items():
        if name not in present:
            api(f'{endpoint}/assets?name={name}', 'POST', upload=path)

    draft = api(endpoint)
    if (not draft['draft'] or draft['tag_name'] != tag or draft['prerelease'] != preview
            or {a['name']: a['digest'] for a in draft['assets']} != expected
            or api(f'commits/refs/tags/{tag}')['sha'] != sha):
        raise ValueError('Draft or tag changed, check the release before retrying')
    if preview:
        api(endpoint, 'PATCH', data=dict(draft=False, prerelease=True, make_latest='false'))
    print(draft['html_url'])


if __name__ == '__main__':
    tag = os.environ['GITHUB_REF_NAME']
    version = json.loads(Path('config/release.json').read_text())['version']
    if not matches(tag, version):
        raise SystemExit('Unexpected release tag')
    publish(os.environ['GITHUB_REPOSITORY'], tag, os.environ['GITHUB_SHA'],
            packages(Path('packages'), '-' in tag))
