# Online play: how it fits together

Xbox LIVE and the Forza servers are gone. This folder gives the game back its online menus with no server of
ours: friends find each other through the public BitTorrent DHT, races run peer to peer through the SDK's race
tunnel, and a local stand-in answers the game's Turn 10 web calls. The player guide is `guide/online.md`.

## Layers

| Layer | Files | What it does |
|---|---|---|
| The game's Turn 10 calls | `turn10_*.cpp`, `turn10_internal.h`, `turn10_standin.h` | A local HTTP server the game's own services talk to (bin/xtsw). Leaderboards and Rivals, Storefront, Auction House, car clubs, Message Center: answered from local files, and fed with what friends and the public board send. It knows nothing about the transport. |
| Friends | `presence_service.*`, `friend_notes.*`, `key_store.*` | Friend codes (Ed25519 keys), encrypted presence notes, invites, and the exchange of laps, ghosts, files, club rosters and messages with friends. |
| The public board | `board.*`, `thumbnail.*` | Signed entries anyone can read: public laps and ghosts, Storefront files, auctions and bids. |
| Transport | `backend.h` (interfaces), `dht_client.*`, `doorbell.*` | Where records and packets go. Default: the BitTorrent DHT and direct UDP. |
| Races | `../online_play.*`, SDK `xnet_tunnel` | The race itself: a sealed UDP tunnel between the games, join codes, hole punching, friend relays, host migration. |
| Optional helpers | `meeting_points.*`, `tools/meetpoint` | Meeting points anyone can run (`tools/meetpoint`, one Python file), to list public races and introduce players behind strict routers. |

The Turn 10 stand-in exchanges data with the layers above it only through the functions in `turn10_standin.h`
(for example `Turn10MyBestLaps` / `Turn10FriendLaps`, `Turn10Blob` / `Turn10FriendBlob`, `Turn10TakeOutbox` /
`Turn10Deliver`). Presence and the board call those; they never reach into the stand-in's files.

## Swapping the DHT for a server

Presence and the board use only the two interfaces in `backend.h`:

- `RecordStore`: signed records under (author, salt) and content chunks by hash. Presence notes, envelopes and
  friend-code pointers, board slots, and board files, ghosts and thumbnails (split into chunks by `board.cpp`).
- `PeerLink`: sealed packets to friends' games (invites, messages, ghosts, files, punch requests).

Which implementation they get is the setting **`fm4_online_backend`** (a launch option, `--fm4_online_backend=dht`,
or a line in `online.toml`: `fm4_online_backend = "dht"`). This build has one backend, `dht`: records on the public
BitTorrent DHT (`dht_client.cpp`) and packets straight to friends over UDP (`doorbell.cpp`). A name the build doesn't
have is logged once and the DHT is used. The log's `Online play:` line names the backend in use.

To add a hosted service:

1. Implement `RecordStore` against the service: `Get` / `Put` for records (keep the newest by sequence number;
   reject a record whose signature doesn't verify, as `dht_client.cpp` does), `GetChunk` / `PutChunk` for chunks.
2. Optionally implement `PeerLink` (for example, a mailbox per friend key on the service) where direct UDP can't
   get through. Every packet is already sealed for its one recipient, so the service only sees sizes.
3. In `backend.h`, add a `BackendKind` (say `kServer`), its name in `ParseBackend` and its line in
   `BackendDescription`; return the new classes from the `kServer` case in `MakeRecordStore` (`dht_client.cpp`) and
   `DefaultPeerLink` (`doorbell.cpp`). Players then pick it with `fm4_online_backend`. Nothing else changes.

The data formats stay the same with any backend: notes are sealed per friend (`friend_notes.cpp`), board entries
are signed by their author (`board.cpp`), and content chunks are checked against their hash. A store can withhold
data, but it can't forge or read it.

The race itself is separate: the race tunnel already takes a relay. A join code names the address to join
through, so a hosted race relay works with no change to the game.

## Settings

All are saved in `online.toml` in the config folder (written by the ONLINE tab); a launch option of the same name
wins for that session.

| Setting | Default | ONLINE tab row | What it does |
|---|---|---|---|
| `fm4_online_play` | `false` | ONLINE PLAY | Online on or off (turns the SDK's `xnet_online` on). Nothing touches the network while it is off. |
| `fm4_online_mode` | `network` | ADVANCED > CONNECTION | `network` (HOME / VPN, and friend codes), `host` or `join` (a join code). Inviting a friend or hosting for them switches to `host`. |
| `fm4_online_network` | `auto` | ADVANCED > NETWORK | The network to play on: `auto`, or a network adapter's name (a VPN's). |
| `fm4_online_join_code` | | ADVANCED > JOIN CODE | The code of the game to join (`join` mode). |
| `fm4_online_who` | `friends` | ADVANCED > WHO CAN JOIN | `friends` (checked by key) or `anyone` (anyone with the join code). |
| `fm4_online_public_address` | | ADVANCED > PUBLIC ADDRESS | The host's address when the router can't say it (port forwarded by hand; the port is then 47624). |
| `fm4_online_friends` | | ADVANCED > NETWORK FRIENDS | `Name=address` list FIND RACE asks directly (HOME / VPN). |
| `fm4_online_tag` | | MY TAG | Up to 4 letters shown beside the name. |
| `fm4_online_public_board` | `true` | PUBLIC BOARD | Post to and read the public board. |
| `fm4_online_instant_invites` | `true` | ADVANCED > INSTANT INVITES | Friends get my address while I'm online (invites at once); off: only while hosting (about 15 s). |
| `xnet_help_relay` | `true` | ADVANCED > HELP FRIENDS CONNECT | Carry a player in my race who can't reach the host. |
| `fm4_online_hide_address` | `false` | ADVANCED > HIDE MY ADDRESS | Only TRUSTED friends get my address; the board goes read-only. |
| `fm4_online_meeting_points` | | ADVANCED > MEETING POINTS | Up to 4 `host:port` helpers. |
| `fm4_online_public_race` | `false` | ADVANCED > PUBLIC RACE | List my race on the meeting points. |
| `fm4_online_stun` | `stun.l.google.com:19302` | (none) | The STUN server for the connection check; empty: none. |
| `fm4_online_backend` | `dht` | (none) | The backend for notes, the board and friend packets (above). |

Debug and test options (launch only): `fm4_online_test_files` (the test tools' request files), `fm4_turn10_capture`
(every Turn 10 request saved), and the SDK's `xnet_trace`, `xnet_stats`, `xnet_dump_file`, `xnet_sim_delay_ms`,
`xnet_sim_jitter_ms`, `xnet_sim_loss_permille`, `xnet_sim_no_direct`, `xnet_sim_restricted`. The SDK's `xnet_relay_*`,
`xnet_address` and `xnet_peers` are set by the game from the settings above (a launch option still wins).

## Files on disk

In the config folder (next to `online.toml`): `identity.key` (my key, sealed with Windows DPAPI), `friends.txt`,
`hidden-players.txt`, `dhtnodes*.txt` (warm DHT node tables, one per store), and the Turn 10 stand-in's folders
`turn10-scores`, `turn10-files`, `turn10-auctions`, `turn10-club` (and `turn10-requests` with capture on). A key
backup goes to `Documents\FM4 online key backup.fm4key`.

## Trust and limits

- Everything from another game is checked before the game sees it: signatures, sizes, laps against the event's
  track (impossible times are dropped), ghosts and files against their structure, names cleaned to printable text.
- HIDE MY ADDRESS keeps the player's internet address from all but TRUSTED friends; HIDE PLAYER hides a player's
  laps, files and auctions.
- The network mode (a LAN or VPN, no race tunnel) trusts that network: the game's lobby answers anyone on it
  (UDP 3076, never forwarded to the internet), as it did on a console LAN.
- No ban list exists without a server; a server-backed `RecordStore` is where one would go.
- The public board can be wiped, not forged: its slots are records under keys every game can derive, so anyone
  can overwrite a slot (and, with the largest version number, keep it). The entries inside are signed by their
  authors, so a slot never shows a forged lap, file or bid. Posts move to another slot when one will not take
  them. A server-backed `RecordStore` is the cure.

## Tests

`tests/online_*_test.cpp`: formats against fixed vectors, the ONLINE tab, and fuzzing of every parser that reads
data from the network.
