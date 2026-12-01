# Copyright (c) 2026, i2kiselev
# BSD 3-Clause License: see LICENSE in the repository root.
"""python3 -m unittest test_meetpoint"""
import unittest

import meetpoint


class FakeSocket:
    def __init__(self):
        self.sent = []

    def sendto(self, data, addr):
        self.sent.append((addr, data.decode('ascii')))


class Clock:
    def __init__(self):
        self.now = 1000.0

    def __call__(self):
        return self.now


HOST = ('203.0.113.7', 47624)
PLAYER = ('198.51.100.9', 50000)


class MeetPointTest(unittest.TestCase):
    def setUp(self):
        self.sock, self.clock = FakeSocket(), Clock()
        self.point = meetpoint.MeetPoint(self.sock, clock=self.clock)

    def test_announce_list_intro(self):
        self.point.handle(b'MP1 ANNOUNCE fm4 player1|2|16|CODE', HOST)
        self.assertEqual(self.sock.sent[-1], (HOST, 'MP1 OK 203.0.113.7:47624'))
        self.point.handle(b'MP1 LIST fm4', PLAYER)
        self.assertEqual(self.sock.sent[-1], (PLAYER, 'MP1 RACES\n203.0.113.7:47624 player1|2|16|CODE'))
        self.point.handle(b'MP1 INTRO fm4 203.0.113.7:47624', PLAYER)
        self.assertIn((HOST, 'MP1 PUNCH 198.51.100.9:50000'), self.sock.sent)
        self.assertIn((PLAYER, 'MP1 PUNCH 203.0.113.7:47624'), self.sock.sent)

    def test_other_games_and_expiry(self):
        self.point.handle(b'MP1 ANNOUNCE fm4 a', HOST)
        self.point.handle(b'MP1 LIST other', PLAYER)
        self.assertEqual(self.sock.sent[-1][1], 'MP1 RACES')
        self.clock.now += 61
        self.point.handle(b'MP1 LIST fm4', PLAYER)
        self.assertEqual(self.sock.sent[-1][1], 'MP1 RACES')

    def test_unlisted_hosts_are_never_introduced(self):
        self.point.handle(b'MP1 INTRO fm4 203.0.113.7:47624', PLAYER)
        self.assertEqual(self.sock.sent, [])

    def test_junk_and_budgets(self):
        for junk in (b'hello', b'MP1 ', b'MP1 ANNOUNCE fm4', b'MP1 ANNOUNCE fm4 ' + b'x' * 200, b'MP1 \xff\xfe',
                     b'MP1 ANNOUNCE fm4 a\x07b', b'MP1 LIST'):
            self.point.handle(junk, PLAYER)
        self.assertEqual(self.sock.sent, [])
        other = ('198.51.100.10', 50001)  # junk counts against its sender's budget too: a fresh sender
        for _ in range(50):
            self.point.handle(b'MP1 LIST fm4', other)
        self.assertEqual(len(self.sock.sent), meetpoint.SENDER_BUDGET)

    def test_parse(self):
        self.assertEqual(meetpoint.parse('1.2.3.4:5'), ('1.2.3.4', 5))
        self.assertEqual(meetpoint.parse('[::1]:5'), ('::1', 5))
        for bad in ('1.2.3.4', 'x:5', '1.2.3.4:0', '1.2.3.4:70000'):
            self.assertIsNone(meetpoint.parse(bad))


if __name__ == '__main__':
    unittest.main()
