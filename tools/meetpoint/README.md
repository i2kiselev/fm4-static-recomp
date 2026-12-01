# meetpoint

A tiny meeting point for peer-to-peer games: public race lists and introductions for players
behind strict routers. One Python file, standard library only. **Anyone can run one**: a game
lets its players add the meeting points they choose, and works without any.

It never carries game traffic and stores nothing on disk. It sees the addresses of the hosts
that announce a public race (they are in the list it hands out: that is the point of a public
race) and of the players who ask; with `-v` it prints them, otherwise it prints nothing.

## Run one

```
python3 meetpoint.py --port 47700
```

Open UDP 47700 on the firewall (and forward it on the router if the machine is at home). A
small VPS, a Raspberry Pi or an always-on PC is plenty: each message is one small datagram.

## Protocol

One UDP datagram per message, plain ASCII, starting `MP1 `:

| Message | From | Answer |
|---|---|---|
| `MP1 ANNOUNCE <game> <listing>` | a host, from its game socket | `MP1 OK <your address as seen here>` |
| `MP1 LIST <game>` | a player | `MP1 RACES` then one line per race: `<host address> <listing>` (newest first, up to 30) |
| `MP1 INTRO <game> <host address>` | a player, from its game socket | to the host `MP1 PUNCH <player address>`, to the player `MP1 PUNCH <host address>` |

`<game>` is up to 32 characters, `<listing>` up to 160 printable characters with no spaces (the
game decides what is in it). A listing lasts 60 seconds after its last announce. Each sender may
send 20 messages a second; a host is introduced to at most 10 players a second; only listed
hosts are introduced.

## Test

```
cd tools/meetpoint
python3 -m unittest test_meetpoint
```

## License

BSD 3-Clause, as the rest of this repository (see LICENSE in the repository root).
