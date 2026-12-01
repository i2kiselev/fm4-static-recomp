# Online play (experimental)

[← Back to the README](../README.md)

Race your friends over the internet or at home, with no Xbox LIVE and no server run by anyone.
Friends find each other through small encrypted notes on the public BitTorrent DHT (the same
network torrents use to find each other); one player hosts the race and the others join it.
Nothing here is the original Xbox LIVE service: it is a new, peer-to-peer way into the game's
own private races.

Everything is on the **ONLINE** tab of **PC OPTIONS**: press **F6** (or hold **BACK + START** on
a controller) and press **LB** until **ONLINE** shows. Its main page has what most players need;
**ADVANCED** (the last row) has the rest, and **B** comes back from it. **SAVE & APPLY** (**Y**)
applies changes at once, no restart needed; changes can't be applied from inside a race lobby.

## Quick start

1. **Turn it on.** Set **ONLINE PLAY** to **ON** and press **SAVE & APPLY**. (Adding a friend
   turns it on too.)
2. **Swap friend codes.** **MY FRIEND CODE** (for example `AAKW-EBWD-33KJ`) is yours for good and
   holds no address: press **A** to copy it and send it to your friend. Put theirs in
   **ADD FRIEND** (**A**, paste with **Ctrl+V**, **Enter**). Both of you add each other; a few
   seconds later each shows the other as **ONLINE**.
3. **Invite.** Press **A** on a friend shown **ONLINE > INVITE**: your game starts hosting and
   the invite goes out. The friend's game shows a **RACE INVITE** box on its main menu; **YES**
   joins. (A friend can also press **A** on a host shown **HOSTING > JOIN**.)
4. **Race.** In the game: **COMMUNITY** > **RACE ONLINE**. The host picks **CREATE RACE**; the
   others pick **FIND RACE** > **USER-CREATED RACES**, where the host's race is listed.

## The main page

| Row | What it does |
|---|---|
| **ONLINE PLAY** | **OFF** (default) or **ON**. |
| **MY FRIEND CODE** | Your code, for friends to add you. **A** copies it. |
| **MY TAG** | Up to 4 letters or digits shown beside your name on leaderboards and Rivals, so friends with the same name can be told apart. |
| *A friend* | **HOSTING > JOIN**, **ONLINE > INVITE** or **OFFLINE**. **X** removes them (your next race then gets a new join code, so an old one they saw stops working). The second slot is **TRUSTED** or **NOT TRUSTED** (see [Your address](#your-address)). |
| **ADD FRIEND** | Type or paste a friend's code (or an `fm4friend:` link). |
| **PUBLIC BOARD** | **ON** (default): your best laps, shared files and auctions go on a public board every player reads, and theirs show in your game (see [Community](#community)). Nobody gets your address. **OFF**: only your friends see them. |
| **ADVANCED** | The rows below. |

## ADVANCED

| Row | What it does |
|---|---|
| **CONNECTION** | How races connect: through friend codes (the default, **HOME / VPN** with the friends above), **HOST** / **JOIN** with a join code, or a home network or VPN (see [Playing over a VPN](#playing-over-a-vpn)). |
| **YOUR CONNECTION** | A check of your internet connection: **GOOD** (your router keeps one address for the game, so friends can reach you) or **STRICT** (it changes it for each player: let a friend with GOOD host), plus **IPV6** when you have it. |
| **INSTANT INVITES** | **ON** (default): invites arrive at once. **OFF**: they take about 15 seconds, and friends only see your address while you host. |
| **HELP FRIENDS CONNECT** | **ON** (default): in a race, your game can carry a player who can't reach the host. |
| **HIDE MY ADDRESS** | **OFF** (default) or **ON**: see [Your address](#your-address). |
| **HIDDEN PLAYERS** | Players you hid (**VIEW GAMER CARD** > **HIDE PLAYER** in the game): their laps, files and auctions no longer show. **A** shows one again. |
| **MEETING POINTS**, **PUBLIC RACE** | Optional: see [Public races](#public-races-and-meeting-points). |
| **BACK UP MY KEY** / **RESTORE MY KEY** | Your friend code lives on this PC only. Back it up with a password (8 or more characters) to `Documents\FM4 online key backup.fm4key`; on a new PC, put that file in Documents, **RESTORE MY KEY**, type the password and restart the game: your friend code stays the same. |

When hosting, **WHO CAN JOIN** decides who gets in: **FRIENDS** (default: only players in your
FRIENDS list, checked by their key, even if your join code gets out) or **ANYONE WITH THE CODE**.
**YOUR JOIN CODE** is the code itself, for friends who aren't in your list.

## Your address

As on the Xbox 360, the players in a race can see the host's internet address. What else sees
it here:

- **Your friends** (only friends: the notes are encrypted for them) see it while you're online
  with **INSTANT INVITES** on, or while you host with it off.
- **A friend who carries another player** (**HELP FRIENDS CONNECT**) is seen by the players in
  that race, like a host.
- The connection check asks a public STUN server what your address looks like from outside
  (the first one in `fm4_online_stun`, by default Google's).
- **Meeting points** you add see it when you look for public races; with **PUBLIC RACE** on, your
  race is listed with your address for anyone to join.

**HIDE MY ADDRESS ON** keeps your address from all but the friends you mark **TRUSTED** (the
second slot on a friend's row: press **RIGHT**, then **A**). Trusted friends join you directly.
Everyone else joins through a trusted friend already in your race (who needs **HELP FRIENDS
CONNECT** on), so they wait until one is there, and their invites take a little longer. To keep
your address from everyone, host through a VPN instead: see [Playing over a VPN](#playing-over-a-vpn).
While it is on, nothing of yours goes on the **PUBLIC BOARD** (your laps, files, auctions, purchases and bids):
the board's entries carry your friend key, and the computers that store them see your address. You can still
read the board. It covers the races you host: when you join someone else's race directly, its host sees your
address, and so do the other players in it (each game keeps the race's player list, to carry on if the host
leaves).

## When a friend can't connect

The game tries, in order: the same home network, IPv6, the router's port (UPnP), hole punching
through both routers, and a friend already in the race who carries the player. If none works,
the joining game says so in a **CAN'T CONNECT** box after about 30 seconds: **YES** keeps
trying, **NO** stops.

What usually fixes it:

- **Let someone else host**: the friend whose **YOUR CONNECTION** says **GOOD** (best with IPV6).
- **If you host and your router has no UPnP**: forward **UDP 47624** to your PC, look up your
  address ("what's my IP") and put it in **PUBLIC ADDRESS**.
- **Mobile or shared connections** (many phone networks and some home providers share one
  address between many customers) often can't host: someone else hosts, or use a VPN.

## Community

With **ONLINE PLAY** on, the game's **COMMUNITY** menu works again, with your friends (and, with
**PUBLIC BOARD** on, every player) standing in for the old Forza servers:

- **LEADERBOARDS** and **RIVALS**: friends' and public laps, with their ghosts to race.
- **STOREFRONT**: share your designs, vinyl groups and tuning setups; buy other players'
  (the credits reach the seller as a **MONEY RECEIVED** message).
- **AUCTION HOUSE**: sell cars to anyone and bid on theirs; the seller's game closes the auction,
  and the winner and seller are told in the **MESSAGE CENTER**.
- **CAR CLUB**: create a club, invite friends, share a garage, and see the club's leaderboards.
- **MESSAGE CENTER**: auction results, money received and club news.

Your game keeps your own copies; a friend's things show while they (or the public board) have
them. **HIDE PLAYER** on a gamer card hides a player you don't want to see.

## Public races and meeting points

To race people who aren't your friends, add a **meeting point**: a small open-source helper
([`tools/meetpoint`](../tools/meetpoint/README.md), one Python file) that anyone can run on a server or an
always-on PC; the project runs none. Put its address in **MEETING POINTS** (**A**, type `address:port`, **Enter**; up to 4). Meeting points
never carry the race: they only list public races and introduce players behind strict routers to
a host, so both routers let the race through.

- **Join one:** the races listed show under **PUBLIC RACES** with their players (**2/16 > JOIN**);
  press **A** on one.
- **List yours:** host with **WHO CAN JOIN** set to **ANYONE WITH THE CODE** and **HIDE MY
  ADDRESS** off, and turn **PUBLIC RACE** on. Your race and its join code then show on your
  meeting points for anyone to join, so everyone who joins sees your address.
- A meeting point sees your internet address when you look for races or list yours.

## Playing over a VPN

A free VPN puts everyone on one virtual network, which always connects and keeps your internet
address private (players only see your VPN address). Everyone installs the same one and joins
the same network; then, in the game, everyone sets **CONNECTION** to **HOME / VPN**, picks the
VPN by its name in **NETWORK** (not **AUTO**) and presses **SAVE & APPLY**. Race as usual:
CREATE RACE / FIND RACE. If the host's race isn't listed, add the host's VPN address under
**NETWORK FRIENDS** > **ADD FRIEND**.

- **Radmin VPN** (Windows, free, no player limit; recommended): install it from
  [radmin-vpn.com](https://www.radmin-vpn.com/), then one player picks **Network > Create
  network** (a name and password) and the others **Network > Join network** with the same name
  and password. The game's **NETWORK** row shows it as **RADMIN VPN**.
- **Tailscale** ([tailscale.com](https://tailscale.com/)) or **ZeroTier**
  ([zerotier.com](https://www.zerotier.com/)): work on Windows, macOS and Linux; the host's
  network has to let the others in (Tailscale: share the host's machine with them; ZeroTier:
  approve them in the network's members list). Their free plans have limits on users or devices.
- **Hamachi** ([vpn.net](https://vpn.net/)): free for up to 5 players in one network. Pick
  **HAMACHI** in **NETWORK**; the host's address is at the top of their Hamachi window.

## If the host leaves

If the host's game closes during a race or in the lobby, the race moves on: within about 5
seconds another player's game takes over as the hub and the others reconnect to it, and the
game itself picks a new host for the race. (With two players, the one left races on alone.)

## Good to know

- Online play is **experimental** and **off by default**. With it on, the COMMUNITY menu and the
  career menu's RIVALS and BUY items stay even when **ONLINE MENU ITEMS** (GAME tab) is
  **HIDDEN**.
- Your friend code is a public key: it identifies you, holds no address, and can't be used to
  find you unless you shared it. Removing a friend makes your notes unreadable to them from then
  on.
- Everyone in a race needs the same game version (disc and update) and this build.
- Nothing is sent to or kept by the project. Like any torrent client, your game talks to other
  computers on the BitTorrent DHT, which see your address but can't read the notes or tell they
  belong to FM4 or to your friends. The only other outside service is the connection check's STUN
  server (Google's by default), which sees your address.
