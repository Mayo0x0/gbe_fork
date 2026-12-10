# GBE Relay – internet multiplayer without port forwarding

Based on `dev` of [Detanup01/gbe_fork](https://github.com/Detanup01/gbe_fork) (state after `release-2026_09_27`, including PR #642).

This release adds **NAT hole punching with a relay server fallback** to the emulator. Players can connect over the internet without anyone forwarding ports on their router or using a VPN – the same approach Steam itself uses (direct connection when possible, otherwise through a relay).

## Changes since `release-2026_12_10-combined`

**Relay protocol 2, not compatible with older versions:** all players and the relay server need this release. An older emulator is told "update GBE (relay protocol 2)" by the new relay; with an older relay, a new emulator stays at "connecting...".

- **End-to-end encryption between the players:** with a shared key everything the players send each other over the internet is encrypted and authenticated (ChaCha20-Poly1305), direct and through the relay. The relay only forwards it and can neither read nor change it, nobody without the key can inject anything, replayed packets are dropped. The hole punching packets are sealed too, so nobody can redirect a player's direct traffic.
  - The key is the new `relay_room_key` in `configs.main.ini`. Only the players know it, it is never sent anywhere.
  - Without `relay_room_key` the `relay_password` is the key. That protects against everyone on the way, but not against whoever runs the relay.
  - Both empty: not encrypted, as before. Players with a different key (or none) don't hear each other.
  - The relay status in the overlay's user info says "end-to-end encrypted" or "not encrypted".
- **The relay password is no longer sent:** the emulator proves to the relay that it knows `relay_password` (HMAC over the relay's cookie).

Tested: self-check with two clients over a simulated network, direct and through the relay (no plaintext on the wire, changed, replayed and forged packets dropped, other or missing key gets nothing through), and the relay server's password check and its answer to an old emulator over UDP. Not tested in a game or between two PCs yet, the relay server only on Windows.

## Changes since `release-2026_12_08-combined`

Two new tabs in the `GBE settings` window of the overlay (experimental build). Both players need this version to compare or send mods.

- **DLCs from Steam:** lists the DLCs of the running game from the public Steam store (no account or web API key) with their names and whether they are already in `configs.app.ini`. The ticked ones are written into `[app::dlcs]` of the local `configs.app.ini`. DLCs that are not in the store (hidden, retired) are missing, `unlock_all=1` covers those.
- **Workshop mods:** manages `steam_settings/mods`.
  - My mods: title, size and SHA-256 hash; enable/disable (the game no longer gets the mod, the files stay), delete, export as a folder, title/description/tags/preview image from Steam.
  - Import from Steam's own workshop folder (titles are shown before the import) and from `GSE Saves/imports/`; `Create mod folder` sets up the folders and the `mods.json` entry for a workshop ID.
  - Friends: `Compare mods` shows by hash which mods are the same, different or missing on one side. Mods can be sent to a friend (the friend accepts first) or requested from a friend (received without a second question once the friend sends them). Every file is checked by hash before the mod is installed.
  - Hashes are only calculated when needed and stored in `steam_settings/mods_hashes.json`, so only new and changed files are read again. A replaced or deleted mod is gone, there is no backup. The tab does not download mods from the workshop.

Tested: sending mods between two game instances with their own game folders on one PC. DLC list and Steam lookups against the live Steam API. Not tested between two PCs or over a relay server yet.

## Changes since `release-2026_12_03b-combined`

- **Overlay: thread safety of images** (review of [Detanup01/gbe_fork#658](https://github.com/Detanup01/gbe_fork/pull/658)): avatars and achievement icons are stored by game threads while the overlay reads them, the image store is now locked. An achievement icon that could not be loaded because the emu was busy is retried on the next frame instead of a whole round later.

Tested: build only, not yet in a game.

## Changes since `release-2026_12_03-combined`

- **Overlay: achievements from Steam without `disable_lan_only`:** the LAN-only network hooks blocked the download ("Could not connect to server"). Only the overlay's download threads may reach Steam now, every other connection of the game stays LAN-only.

Tested: Teardown without `disable_lan_only`, download and writing work.

## Changes since `release-2026_12_02-combined`

- **Overlay: achievements from Steam** (experimental build): new tab `Achievements from Steam` in the `GBE settings` window. It downloads the achievements of the running game from Steam's public `IPlayerService/GetGameAchievements` web API, no Steam account or web API key needed: API names, names and descriptions (hidden ones too), hidden flag, both icons and the global unlock rate.
  - Tick the languages you want, English is always included and the emu's language is preselected.
  - `Write achievements.json and icons` writes `steam_settings/achievements.json` and downloads the icons into `steam_settings/images/`. An existing file is merged (other languages and extra fields like `progress` are kept) and backed up into `GSE Saves/settings_backups/<date>/`.
  - Steam does not publish stats this way, `stats.json` is not touched. Restart the game afterwards.

Tested: download and writing with a standalone self-check (offline and against Steam) and in Teardown.

## Changes since `release-2026_12_01-relay-3`

No changes to the relay protocol, the relay server from `release-2026_12_01-relay-3` keeps working.

- **Lobby: former host can rejoin** (behavior described in [Detanup01/gbe_fork#650](https://github.com/Detanup01/gbe_fork/issues/650)): after the host left and another player hosted a new lobby, the former host bounced back into the dead lobby, was kicked (`kick:1`) or got stale game state from the old session. Fixed in the lobby callbacks and in `ISteamNetworkingMessages` (messages of a session are held back until the game accepts it; ended sessions drop their queued messages).
- **Overlay: settings editor** ("GBE settings"): every key of the `configs.*.ini` files with description and default, shows where each value comes from (local_save, local, global, default), edits the list files, zip export/import with preview and compares the settings with a friend.
- **Invites:** hotkey `auto_send_invite_hotkey` (e.g. `ctrl+F8`) sends invites; notification "Invitation sent to ..."; friend context menu "Invite lists" edits `auto_accept_invite.txt` / `auto_send_invite.txt`; `auto_send_invite.txt` now also works when the game invites without a Steam lobby.
- **Bug fixes from a code review:** crashes and memory bugs in gameserver, HTTP, overlay notifications, inventory, voice chat, UGC, ColdClientLoader and others, plus several logic bugs (stats, favorites, networking session info, timeline).

Tested: Teardown with 3 instances on one PC (LAN and relay mode), host leaves and another player hosts. Not tested on separate PCs or across NAT yet.

## Changes since `release-2026_12_01-relay-2`

The relay server is now built to serve many players and groups, e.g. as a community relay.

> **Update the emulator of all players before you update the relay server.** The new relay rejects emulators from older releases ("emulator too old for this relay, please update"). The new emulator still works with an old relay.

- **Scales with the number of players:** groups (game + room) and steam ids are indexed, so relaying a packet and building a peer list don't depend on the total number of clients. Measured locally with 3000 clients in groups of 32 and 60,000 relayed packets/s: about a third of one CPU core, 5 MB of memory, no loss (the previous relay needed 81% of a core and lost 22% of the packets).
- **No spoofed registrations:** a client has to prove that it receives packets at its address (cookie handshake) before it is registered. Nobody can register with a fake address or abuse the relay to flood someone else.
- **Ids can't be taken over:** every emulator instance has a secret token. A player's id can only move to another address (e.g. after a NAT change) with that token.
- **Limits**, all configurable on the relay: clients in total (`--max-clients`, default 10000), per public IP (`--max-clients-per-ip`, 64), per game + room (`--max-group-size`, 64), bandwidth per client (`--client-rate`, 2048 KB/s) and in total (`--total-rate`), registrations per IP (`--register-rate`, 30/s).
- **Monitoring:** the relay logs a stats line every 60 seconds (clients, groups, traffic, drops).
- **Overlay:** if the relay rejects you, the user info shows why ("room is full", "this id is already in use", ...).
- **Use rooms for many players:** every player connects to every other player of the same game and room, so split players into rooms (`relay_room`) instead of one big group.

## Changes in `release-2026_12_01-relay-2`

Robustness fixes from the code review of [Detanup01/gbe_fork#657](https://github.com/Detanup01/gbe_fork/pull/657). Update the emulator for all players and the relay server.

- **Faster disconnect detection:** whether a player is still there now depends on recent traffic instead of "ever received". A player whose game crashed is detected after the normal 20 s timeout (was ~50 s).
- **Bounded memory:** at most ~5 MB of unacknowledged reliable data per player. Further reliable sends fail like a full Steam send buffer instead of growing without limit. Maximum message size is now 16 MiB (was 64 MiB).
- **Safer direct connections:** only a hole punch packet with the player's session can set the direct address. Messages are only delivered if their sender id belongs to the player they came from.
- **Clean resets:** if a KCP stream breaks, both sides restart in sync instead of only one.
- **No stalls from DNS:** the relay address is resolved in the background. If the relay stops answering, it is resolved again, so a relay with a dynamic IP is found again after an address change.
- **Relay server:** a player re-registering from a new address only replaces entries of the same game and room.
- **Overlay crash fixed for release builds:** opening the overlay while another player was in the friends list crashed the game in **release** builds too, not only in debug builds. This makes the context menu fix below important for everyone using the experimental overlay.

## New features

### Relay server (`tools/relay`)
- New command line tool `gbe_relay_x64` / `gbe_relay_x32` (Windows and Linux), included in the package under `tools/relay/`.
- Runs on a publicly reachable machine (e.g. a VPS), needs only **one UDP port** (default `27999`).
- Arguments: `--port`, `--password` (optional, clients with a wrong password are rejected), `--verbose`, and the limits listed above.
- Players are grouped by **AppID + optional room**; only players of the same group see each other.
- Tells every client its public address and the addresses (public + local) of the other players, and forwards traffic when no direct connection is possible.

### Relay client in the emulator
- Registers at the relay and connects to every other player:
  1. **LAN** – if a player is found on the local network, everything works over TCP as before.
  2. **P2P** – UDP hole punching to the public and local address; when it works, traffic goes directly.
  3. **Relay** – if hole punching fails (e.g. mobile networks/CGNAT, symmetric NAT), traffic goes through the relay server.
- Data flows through the relay right away and switches to the direct path automatically once hole punching succeeds. If the direct path dies, traffic continues seamlessly through the relay.
- Reliable messages use [KCP](https://github.com/skywind3000/kcp) (MIT, v1.7) over UDP, unreliable packets are sent as plain UDP datagrams.
- **Guaranteed order:** reliable messages to a player always use one path at a time. Switching from relay/KCP to LAN TCP only happens once all KCP data was acknowledged, so messages can't overtake each other.
- Relay packets share the UDP socket of the LAN discovery and are fully compatible with players that have no relay configured.
- Relay and peer addresses are automatically allowed through the LAN-only network hooks of the experimental builds.

### Overlay (experimental build)
- **Connection type per friend** in the friends list: colored `[LAN]` (green), `[P2P]` (blue) or `[Relay]` (orange) with a tooltip.
- **Relay status in "Toggle User Info":** server, room, own public address, number of other players and how many of them are connected via P2P – or why there is no connection (`connecting...`, `rejected, wrong password?`, `server address not resolved`).

## Configuration

In `steam_settings/configs.main.ini` of **every** player (see also `steam_settings.EXAMPLE/configs.main.EXAMPLE.ini`):

```ini
[main::connectivity]
relay_server=relay.example.com:27999
relay_room=myroom
relay_password=secret
```

| Key | Description |
|---|---|
| `relay_server` | Address of the relay server `host:port` (port optional, default `27999`). Empty = relay disabled. |
| `relay_room` | Optional room name, only players with the same room (and the same game) see each other. |
| `relay_password` | Optional, required if the relay was started with `--password`. |

Starting the relay:

```
gbe_relay_x64 --port 27999 --password secret
```

Diagnostics: the environment variable `GBE_RELAY_FORCE_RELAY=1` disables hole punching, so all traffic goes through the relay. The debug builds log registration, peers and direct connections in `STEAM_LOG_*.log`. Details: `tools/relay/README.relay.md`.

## Bug fixes
- **Overlay deadlock:** the render thread called into `Steam_User_Stats` while holding `overlay_mutex` (lock order inversion with `global_mutex`). Fixed, achievement icons are now only loaded with `try_lock`.
- **Crash on game invite:** a `GAME_INVITE` from an unknown player caused a null pointer dereference.
- **Infinite recursion:** `ISteamController::TriggerHapticPulse(uint32 index, ...)` called itself.
- **Crash in the game server:** `SendUserConnectAndAuthenticate` dereferenced a null `pSteamIDUser`.
- **Overlay crash with a friend in the list:** the friends list context menu passed an outdated ImGui flag. ImGui's check is active in debug and release builds, so opening the overlay aborted the game as soon as a friend was shown.

## Tested
- Teardown with 2 PCs: on the same LAN (`[LAN]`) and with one PC on a mobile hotspot (`[Relay]` – hole punching is not possible through the carrier's CGNAT, the relay took over and the game ran without problems).
- Local tests: relay with hole punching, forced relay, switching relay → LAN without ordering errors, wrong password, separate rooms, killing one player mid-session.
- `release-2026_12_01-relay-2`: Teardown with 2 PCs on the same LAN, overlay with a friend in the list (release build).
- This release: relay load test (up to 3000 clients, 60,000 packets/s) and checks of all protections and limits, plus the local game scenarios above. Not tested in a game over the internet yet; the relay server was only run on Windows.

## Limitations
- No encryption – the relay and the network can see the game traffic.
- One relay process uses one CPU core. For more load, run several relays and split the players between them.
- IPv4 only.
- Only traffic sent through the Steam networking interfaces goes through the relay. Games that connect to an IP address by themselves (e.g. dedicated servers) still need a reachable address.
- The relay's UDP port must be open in the server firewall for all players (including changing mobile IPs).
