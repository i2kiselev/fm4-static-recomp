#!/usr/bin/env python3
# Copyright (c) 2026, i2kiselev
# BSD 3-Clause License: see LICENSE in the repository root.
"""meetpoint: a tiny meeting point for peer-to-peer games. Anyone can run one.

It does two things, and never carries game traffic:
  1. Public race lists: a host announces its race (from its game socket, so the address seen here is the one
     other players can reach); players ask for the list of a game.
  2. Introductions: a player behind a strict router asks to be introduced to a listed host; both are told the
     other's address at the same moment, so both routers open when they send to each other (hole punching).

Protocol: one UDP datagram per message, plain text, starting "MP1 ":
  MP1 ANNOUNCE <game> <listing>     host -> here   (listing: up to 160 printable characters, no spaces kept as is)
                                    here -> host:  MP1 OK <your address as seen here>
  MP1 LIST <game>                   player -> here
                                    here -> player: MP1 RACES\n<host address> <listing>\n... (newest first, <= 30)
  MP1 INTRO <game> <host address>   player -> here (from its game socket)
                                    here -> host:   MP1 PUNCH <player address>
                                    here -> player: MP1 PUNCH <host address>
A listing expires 60 s after its last announce. Every sender has a budget (20 messages a second); a host is
introduced to at most 10 players a second. Nothing is written to disk; addresses are not logged unless -v.

Run:  python3 meetpoint.py [--port 47700] [--bind 0.0.0.0] [-v]
Needs only the Python 3 standard library (3.8+). Open the UDP port on your firewall/router.
"""
import argparse
import socket
import time

MAGIC = b'MP1 '
LISTING_LIFE = 60.0
MAX_LISTING = 160
MAX_LISTINGS = 2000       # all games together
MAX_GAME = 32
LIST_REPLY_MAX = 30
SENDER_BUDGET = 20        # messages a second from one address
INTRO_BUDGET = 10         # introductions a second to one host


def show(addr):
    host, port = addr[0], addr[1]
    if host.startswith('::ffff:'):
        host = host[7:]
    return f'[{host}]:{port}' if ':' in host else f'{host}:{port}'


def parse(text):
    """'1.2.3.4:5' or '[::1]:5' -> (host, port), or None."""
    try:
        if text.startswith('['):
            host, port = text[1:].split(']:', 1)
        else:
            host, port = text.rsplit(':', 1)
        port = int(port)
        if not 0 < port < 65536:
            return None
        socket.inet_pton(socket.AF_INET6 if ':' in host else socket.AF_INET, host)
        return host, port
    except (ValueError, OSError):
        return None


class MeetPoint:
    def __init__(self, sock, verbose=False, clock=time.monotonic):
        self.sock, self.verbose, self.clock = sock, verbose, clock
        self.listings = {}   # (game, host address text) -> (listing, last announce)
        self.budgets = {}    # address text -> (window start, count)
        self.intros = {}     # host address text -> (window start, count)

    def log(self, text):
        if self.verbose:
            print(time.strftime('%H:%M:%S'), text, flush=True)

    def send(self, addr, data):
        try:
            self.sock.sendto(data, addr)
        except OSError:
            pass

    def within(self, table, key, limit, now):
        start, count = table.get(key, (now, 0))
        if now - start >= 1.0:
            start, count = now, 0
        count += 1
        table[key] = (start, count)
        if len(table) > 50000:
            table.clear()  # a spray from many addresses: start again rather than grow
        return count <= limit

    def expire(self, now):
        for key in [k for k, (_, at) in self.listings.items() if now - at > LISTING_LIFE]:
            del self.listings[key]

    def handle(self, data, addr):
        now = self.clock()
        if not data.startswith(MAGIC) or len(data) > 600:
            return
        me = show(addr)
        if not self.within(self.budgets, me, SENDER_BUDGET, now):
            return
        try:
            parts = data[len(MAGIC):].decode('ascii').strip().split(' ')
        except UnicodeDecodeError:
            return
        if not parts or any(not p.isprintable() for p in parts):
            return
        kind, args = parts[0], parts[1:]
        if kind == 'ANNOUNCE' and len(args) == 2 and 0 < len(args[0]) <= MAX_GAME and 0 < len(args[1]) <= MAX_LISTING:
            key = (args[0], me)
            if key not in self.listings and len(self.listings) >= MAX_LISTINGS:
                self.expire(now)
                if len(self.listings) >= MAX_LISTINGS:
                    return
            self.listings[key] = (args[1], now)
            self.send(addr, f'MP1 OK {me}'.encode('ascii'))
            self.log(f'announce {args[0]} from {me}')
        elif kind == 'LIST' and len(args) == 1:
            self.expire(now)
            mine = sorted(((at, host, listing) for (game, host), (listing, at) in self.listings.items()
                           if game == args[0]), reverse=True)[:LIST_REPLY_MAX]
            body = 'MP1 RACES' + ''.join(f'\n{host} {listing}' for _, host, listing in mine)
            self.send(addr, body.encode('ascii'))
            self.log(f'list {args[0]}: {len(mine)}')
        elif kind == 'INTRO' and len(args) == 2:
            entry = self.listings.get((args[0], args[1]))
            target = parse(args[1])
            if not entry or not target or now - entry[1] > LISTING_LIFE:
                return  # only listed hosts are introduced
            if not self.within(self.intros, args[1], INTRO_BUDGET, now):
                return
            self.send(target, f'MP1 PUNCH {me}'.encode('ascii'))
            self.send(addr, f'MP1 PUNCH {args[1]}'.encode('ascii'))
            self.log(f'intro {me} -> {args[1]}')


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--port', type=int, default=47700)
    ap.add_argument('--bind', default='::', help='address to listen on (default: all, IPv6 and IPv4)')
    ap.add_argument('-v', '--verbose', action='store_true', help='print each message (with addresses)')
    args = ap.parse_args()
    family = socket.AF_INET6 if ':' in args.bind else socket.AF_INET
    sock = socket.socket(family, socket.SOCK_DGRAM)
    if family == socket.AF_INET6:
        sock.setsockopt(socket.IPPROTO_IPV6, socket.IPV6_V6ONLY, 0)
    sock.bind((args.bind, args.port))
    print(f'meetpoint listening on UDP {args.port}', flush=True)
    point = MeetPoint(sock, args.verbose)
    while True:
        try:
            data, addr = sock.recvfrom(1024)
        except ConnectionResetError:
            continue  # Windows: an earlier send's ICMP "port unreachable"
        point.handle(data, addr)


if __name__ == '__main__':
    main()
