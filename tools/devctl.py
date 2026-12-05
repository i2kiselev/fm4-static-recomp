# Copyright (c) 2026, i2kiselev
# BSD 3-Clause License: see LICENSE in the repository root.
"""Drive the running game through its dev control channel (--fm4_dev_tools=true; the commands are in
src/dev_channel.h). Each command is answered when it is done.

    python tools/devctl.py ping "press A" "wait 500" "cam on" "shot C:/frame.bmp"
    python tools/devctl.py --wait 90 ping          retry until the game is up, up to 90 s
    python tools/devctl.py --pipe fm4dev2 ping     another copy's channel (--fm4_dev_pipe=fm4dev2)
    python tools/devctl.py - < steps.txt           one command per line from a file ('#' comments)

Prints one line per command ("ok ..." / "error ..."); exits 1 on the first error. "press" needs the game
started with FM4_STATIC_RECOMP_INPUT_SCRIPT naming a scripted input file (an empty text file will do).
From Python: from devctl import Channel; with Channel() as c: c.run('ping')
"""
import argparse
import sys
import time


class Channel:
    def __init__(self, pipe='fm4dev', wait=0.0):
        path = '\\\\.\\pipe\\' + pipe
        deadline = time.time() + wait
        while True:
            try:
                self.f = open(path, 'r+b', buffering=0)
                return
            except OSError:
                if time.time() >= deadline:
                    raise SystemExit(f'devctl: no dev channel at {path} (is the game running with '
                                     '--fm4_dev_tools=true?)')
                time.sleep(0.5)

    def run(self, command):
        self.f.write((command.strip() + '\n').encode('utf-8'))
        reply = b''
        while not reply.endswith(b'\n'):
            chunk = self.f.read(1)
            if not chunk:
                raise SystemExit('devctl: the game closed the channel')
            reply += chunk
        return reply.decode('utf-8').strip()

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.f.close()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('commands', nargs='*', help="commands, or '-' to read them from standard input")
    ap.add_argument('--pipe', default='fm4dev', help='the channel name (--fm4_dev_pipe), default fm4dev')
    ap.add_argument('--wait', type=float, default=0.0, help='seconds to keep trying to connect')
    args = ap.parse_args()
    commands = args.commands
    if commands == ['-']:
        commands = [l.split('#', 1)[0].strip() for l in sys.stdin]
        commands = [c for c in commands if c]
    if not commands:
        ap.error('no commands')
    with Channel(args.pipe, args.wait) as c:
        for command in commands:
            reply = c.run(command)
            print(f'{command} -> {reply}')
            if not reply.startswith('ok'):
                return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
