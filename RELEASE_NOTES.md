# GBE Combined – relay, overlay settings, workshop mods and fixes

Based on `dev` of [Detanup01/gbe_fork](https://github.com/Detanup01/gbe_fork) (state after `release-2026_09_27`, including PR #642). This build combines all features and fixes from my branches. The overview below describes the current state, the changelog per release follows at the end.

> **Relay protocol 2:** all players and the relay server need this release (or newer). An older emulator is told "update GBE (relay protocol 2)" by the new relay; with an older relay, a new emulator stays at "connecting...".

## Overview

### Internet multiplayer without port forwarding (relay)
NAT hole punching with a relay server fallback, the same approach Steam itself uses: direct connection when possible, otherwise through a relay. Nobody needs to forward ports or use a VPN.

- **Relay server** (`tools/relay/`, `gbe_relay_x64` / `gbe_relay_x32` for Windows and Linux): runs on a publicly reachable machine (e.g. a VPS) and needs only **one UDP port** (default `27999`). Players are grouped by **AppID + optional room**, only players of the same group see each other.
- **Relay client in the emulator**, per player:
  1. **LAN** – a player on the local network is reached over TCP as before.
  2. **P2P** – UDP hole punching to the public and local address; when it works, traffic goes directly.
  3. **Relay** – if hole punching fails (mobile networks/CGNAT, symmetric NAT), traffic goes through the relay server.
  
  Data flows through the relay right away and switches to the direct path once hole punching succeeds; if the direct path dies, it continues through the relay. Reliable messages use [KCP](https://github.com/skywind3000/kcp) (MIT, v1.7) and keep their order when the path changes. Players without a relay configured stay fully compatible, relay and peer addresses are allowed through the LAN-only hooks of the experimental builds.
- **End-to-end encryption:** with a shared key everything the players send each other is encrypted and authenticated (ChaCha20-Poly1305), direct and through the relay, including the hole punching packets. The relay only forwards it and can neither read nor change it; injected, changed or replayed packets are dropped. The key is `relay_room_key` (never sent anywhere), otherwise `relay_password`, see [Configuration](#configuration).
- **Relay password is never sent:** the emulator proves to the relay that it knows it (HMAC over the relay's cookie).
- **Built for community relays:** cookie handshake against spoofed registrations, secret per-instance token so ids can't be taken over, configurable limits (clients in total / per IP / per room, bandwidth, registration rate), a stats line every 60 s. Measured locally: 3000 clients in groups of 32 and 60,000 relayed packets/s with about a third of one CPU core and 5 MB of memory, no loss.
- **Robustness:** disconnects detected after the normal 20 s timeout, at most ~5 MB of unacknowledged reliable data per player (max. message size 16 MiB), relay address resolved in the background and again when the relay stops answering (dynamic IPs).

### Overlay (experimental build)
- **Connection type per friend** in the friends list: `[LAN]` (green), `[P2P]` (blue) or `[Relay]` (orange).
- **Relay status in "Toggle User Info":** server, room, own public address, number of players, how many via P2P, "end-to-end encrypted" / "not encrypted" – or why there is no connection (`connecting...`, `rejected: wrong password`, `rejected: room is full`, `server address not resolved`, ...).
- **`GBE settings` window** with these tabs:
  - **Settings editor:** every key of the `configs.*.ini` files with description and default, shows where each value comes from (local_save, local, global, default), edits the list files, zip export/import with preview, compares the settings with a friend.
  - **Achievements from Steam:** downloads names, descriptions (hidden ones too), icons and global unlock rates of the running game from Steam's public web API, no account or API key. Writes `steam_settings/achievements.json` (merged, with backup) and the icons. Works without `disable_lan_only`: only the overlay's download threads may reach Steam, the game stays LAN-only.
  - **DLCs from Steam:** lists the DLCs of the running game from the public Steam store and writes the ticked ones into `[app::dlcs]` of `configs.app.ini`. DLCs that are not in the store (hidden, retired) are missing, `unlock_all=1` covers those.
  - **Workshop mods:** manages `steam_settings/mods`: title, size and SHA-256 hash; enable/disable, delete, export, details from Steam; import from Steam's own workshop folder (titles shown before the import) and from `GSE Saves/imports/`; compare mods with a friend by hash, send mods to a friend (the friend accepts first) or request them from a friend, every file checked by hash before install. Hashes are cached in `steam_settings/mods_hashes.json`. No backups of replaced mods, no download from the workshop.
  - **gen.emu.sharp:** runs the external config generator [gen.emu.sharp](https://github.com/Mayo0x0/gen.emu.sharp/releases) for the running game, so the overlay also gets what the public web APIs don't have: `stats.json`, controller configs, depots, branches and cloud save paths. Login in the overlay: anonymous, account + password with the Steam Guard code typed into the overlay, or a QR code shown in the overlay for the Steam mobile app; stored logins are kept by gen.emu.sharp and can be logged out. Shows the tool's log and a preview of the changes, then takes the result into `steam_settings` with a backup.
  - Comparing settings and mods needs this version on both sides.

### Lobby and invites
- **Former host can rejoin** (behavior described in [Detanup01/gbe_fork#650](https://github.com/Detanup01/gbe_fork/issues/650)): no more bouncing back into a dead lobby, `kick:1` or stale game state from the old session.
- **Invites:** hotkey `auto_send_invite_hotkey` (e.g. `ctrl+F8`), notification "Invitation sent to ...", friend context menu "Invite lists" edits `auto_accept_invite.txt` / `auto_send_invite.txt`; `auto_send_invite.txt` also works when the game invites without a Steam lobby.

### Bug fixes
- **Overlay:** deadlock between `overlay_mutex` and `global_mutex`, crash as soon as a friend was shown in the list (debug and release builds), image store now thread safe, achievement icons retried on the next frame.
- **Crashes:** `GAME_INVITE` from an unknown player, `SendUserConnectAndAuthenticate` with a null `pSteamIDUser`, infinite recursion in `ISteamController::TriggerHapticPulse`.
- **Code review fixes:** crashes and memory bugs in gameserver, HTTP, overlay notifications, inventory, voice chat, UGC, ColdClientLoader and others, plus several logic bugs (stats, favorites, networking session info, timeline).

## Configuration

In `steam_settings/configs.main.ini` of **every** player (see also `steam_settings.EXAMPLE/configs.main.EXAMPLE.ini`):

```ini
[main::connectivity]
relay_server=relay.example.com:27999
relay_room=myroom
relay_password=secret
relay_room_key=only-we-know-this
```

| Key | Description |
|---|---|
| `relay_server` | Address of the relay server `host:port` (port optional, default `27999`). Empty = relay disabled. |
| `relay_room` | Optional room name, only players with the same room (and the same game) see each other. |
| `relay_password` | Optional, required if the relay was started with `--password`. Never sent, the emulator only proves that it knows it. |
| `relay_room_key` | Optional key for end-to-end encryption, never sent anywhere. Empty: `relay_password` is the key, which protects against everyone on the way but not against whoever runs the relay. Both empty: not encrypted. Players with a different key (or none) don't hear each other. |

Starting the relay:

```
gbe_relay_x64 --port 27999 --password secret
```

Further arguments: `--verbose`, `--max-clients` (default 10000), `--max-clients-per-ip` (64), `--max-group-size` (64), `--client-rate` (2048 KB/s), `--total-rate`, `--register-rate` (30/s). Every player connects to every other player of the same game and room, so split many players into rooms instead of one big group.

Diagnostics: the environment variable `GBE_RELAY_FORCE_RELAY=1` disables hole punching, so all traffic goes through the relay. The debug builds log registration, peers and direct connections in `STEAM_LOG_*.log`. Details: `tools/relay/README.md`.

## Limitations
- The gen.emu.sharp tab needs gen.emu.sharp (about 111 MB) in `GSE Saves/gen.emu.sharp/`, it is not part of this release.
- Without `relay_room_key` and `relay_password` the traffic between the players is not encrypted. With only `relay_password`, whoever runs the relay could read it.
- One relay process uses one CPU core. For more load, run several relays and split the players between them.
- IPv4 only.
- Only traffic sent through the Steam networking interfaces goes through the relay. Games that connect to an IP address by themselves (e.g. dedicated servers) still need a reachable address.
- The relay's UDP port must be open in the server firewall for all players (including changing mobile IPs).

## Tested
- Relay: Teardown with 2 PCs on the same LAN (`[LAN]`) and with one PC on a mobile hotspot (`[Relay]`, CGNAT). Local tests with hole punching, forced relay, switching relay → LAN, wrong password, separate rooms, killing a player mid-session; load test up to 3000 clients.
- Encryption: self-check with two clients over a simulated network, direct and through the relay, and the relay's password check over UDP. **Not tested in a game or between two PCs yet.**
- Lobby/invites: Teardown with 3 instances on one PC (LAN and relay mode).
- Overlay: achievements in Teardown; workshop mods sent between two game instances on one PC; DLC list and Steam lookups against the live Steam API. Mod sharing not tested between two PCs or over a relay yet.
- gen.emu.sharp tab: Teardown with an anonymous run and taking the result over, QR code display, cancel, the tool ends with the game. Login with password + Steam Guard code and a scanned QR code not tested in the overlay yet (they work in gen.emu.sharp itself). The Linux build compiles but was not run.
- The relay server was only run on Windows.

---

# Changelog

## `release-2026_12_27-combined`

Bug fixes from the reviews of [Detanup01/gbe_fork#659](https://github.com/Detanup01/gbe_fork/pull/659), [#664](https://github.com/Detanup01/gbe_fork/pull/664) and [#665](https://github.com/Detanup01/gbe_fork/pull/665), no new features.

- **Last message of the host got lost:** messages received right before the other side closed a session (`ISteamNetworkingMessages`) could be dropped. Teardown then showed "disconnected" instead of "the host ended the session".
- **Closed sessions** behave like in Valve's GameNetworkingSockets: the next message restarts an established session, one that was never accepted reports `k_EResultNoConnection`. Late packets of an older session no longer affect the current one.
- **Left lobby:** its dropped callbacks are also removed from the results kept for handlers that are registered later.
- **Invites go to the right lobby:** the overlay's invite button kept inviting to the lobby from the game's invite dialog after leaving it. Button and `auto_send_invite_hotkey` now pick the lobby the same way.
- **Invite hotkey:** an invalid value like `F8+F9` disables the hotkey instead of leaving `F8` active. Only invitations that were really sent are counted.
- **Invite lists:** a failed write can no longer leave an empty `auto_accept_invite.txt` / `auto_send_invite.txt` behind, which would mean "everyone".
- **Stats:** negative session lengths in `AVGRATE` stats are kept.

Tested: sessions, hotkey and lobby selection with two local processes, saving the invite lists including a locked file. The session and lobby fixes also with 3 Teardown instances on one PC (LAN, changing hosts), with the build of the PR branch. Not tested: the overlay's invite button in a game, the stats fix, separate PCs and the relay.

## `release-2026_12_21-combined`

Bug fixes from the review of [Detanup01/gbe_fork#658](https://github.com/Detanup01/gbe_fork/pull/658), no new features.

- **Achievement notifications without an icon:** with `paginated_achievements_icons=0` a notification could be shown without its icon when the emulator was busy at that moment. It now waits for the icon, 500 ms at most. The default (`10`) was not affected.
- **Less waiting for the game:** loading achievement icons in the background no longer blocks other Steam API calls of the game while an icon is uploaded to the GPU.
- **Game invites from players who are not in the friends list** reach the game again when the overlay is disabled or the invite is accepted automatically. The earlier crash fix dropped them completely. When the overlay would have to show the invite, it is still ignored.

Tested: Windows builds only, not tested in a game.

## `release-2026_12_13-combined`

New tab **gen.emu.sharp** in the `GBE settings` window of the overlay (experimental build).

- Runs the external generator [gen.emu.sharp](https://github.com/Mayo0x0/gen.emu.sharp/releases) for the running game as a separate process. Put the files of a gen.emu.sharp release into `GSE Saves/gen.emu.sharp/` (the tab shows the folder and opens it); this folder is shared by all games, gen.emu.sharp keeps its logins and output there.
- Login: anonymous (no stats and achievements), account + password (passed in the environment, not on the command line) with the Steam Guard code typed into the overlay, or a QR code drawn in the overlay for the Steam mobile app. Stored logins can be picked from a list and logged out.
- The tool's log is shown live. The result is previewed first (changed ini values, list and data files, controller files), `Take over into steam_settings` backs up everything it replaces into `GSE Saves/settings_backups/`.
  - Ini files are merged, other local values stay. `unlock_all` is never taken over (gen.emu.sharp always writes `0`).
  - Controller configs replace the action sets (`.txt`) of `steam_settings/controller`, the `glyphs` folder stays.
- The tool ends with the game (and with `Cancel`) and gets no other handles of the game process. On Linux `LD_PRELOAD` is removed from its environment.

Tested: Teardown with an anonymous run and taking the result over (DLCs, cloud save paths, branches, depots, languages; `unlock_all` unchanged), QR code display, cancel, killing the game while the tool waits for a QR login. Not tested in the overlay yet: login with password + Steam Guard code and a scanned QR code. Linux build not compiled.

## `release-2026_12_10b-combined`

**Relay protocol 2, not compatible with older versions** (see the note at the top).

- **End-to-end encryption between the players:** with a shared key everything the players send each other over the internet is encrypted and authenticated (ChaCha20-Poly1305), direct and through the relay. The relay only forwards it and can neither read nor change it, nobody without the key can inject anything, replayed packets are dropped. The hole punching packets are sealed too, so nobody can redirect a player's direct traffic.
  - The key is the new `relay_room_key` in `configs.main.ini`. Only the players know it, it is never sent anywhere.
  - Without `relay_room_key` the `relay_password` is the key. That protects against everyone on the way, but not against whoever runs the relay.
  - Both empty: not encrypted, as before. Players with a different key (or none) don't hear each other.
  - The relay status in the overlay's user info says "end-to-end encrypted" or "not encrypted".
- **The relay password is no longer sent:** the emulator proves to the relay that it knows `relay_password` (HMAC over the relay's cookie).

Tested: self-check with two clients over a simulated network, direct and through the relay (no plaintext on the wire, changed, replayed and forged packets dropped, other or missing key gets nothing through), and the relay server's password check and its answer to an old emulator over UDP. Not tested in a game or between two PCs yet, the relay server only on Windows.

## `release-2026_12_10-combined`

Two new tabs in the `GBE settings` window of the overlay (experimental build). Both players need this version to compare or send mods.

- **DLCs from Steam:** lists the DLCs of the running game from the public Steam store (no account or web API key) with their names and whether they are already in `configs.app.ini`. The ticked ones are written into `[app::dlcs]` of the local `configs.app.ini`. DLCs that are not in the store (hidden, retired) are missing, `unlock_all=1` covers those.
- **Workshop mods:** manages `steam_settings/mods`.
  - My mods: title, size and SHA-256 hash; enable/disable (the game no longer gets the mod, the files stay), delete, export as a folder, title/description/tags/preview image from Steam.
  - Import from Steam's own workshop folder (titles are shown before the import) and from `GSE Saves/imports/`; `Create mod folder` sets up the folders and the `mods.json` entry for a workshop ID.
  - Friends: `Compare mods` shows by hash which mods are the same, different or missing on one side. Mods can be sent to a friend (the friend accepts first) or requested from a friend (received without a second question once the friend sends them). Every file is checked by hash before the mod is installed.
  - Hashes are only calculated when needed and stored in `steam_settings/mods_hashes.json`, so only new and changed files are read again. A replaced or deleted mod is gone, there is no backup. The tab does not download mods from the workshop.

Tested: sending mods between two game instances with their own game folders on one PC. DLC list and Steam lookups against the live Steam API. Not tested between two PCs or over a relay server yet.

## `release-2026_12_08-combined`

- **Overlay: thread safety of images** (review of [Detanup01/gbe_fork#658](https://github.com/Detanup01/gbe_fork/pull/658)): avatars and achievement icons are stored by game threads while the overlay reads them, the image store is now locked. An achievement icon that could not be loaded because the emu was busy is retried on the next frame instead of a whole round later.

Tested: build only, not yet in a game.

## `release-2026_12_03b-combined`

- **Overlay: achievements from Steam without `disable_lan_only`:** the LAN-only network hooks blocked the download ("Could not connect to server"). Only the overlay's download threads may reach Steam now, every other connection of the game stays LAN-only.

Tested: Teardown without `disable_lan_only`, download and writing work.

## `release-2026_12_03-combined`

- **Overlay: achievements from Steam** (experimental build): new tab `Achievements from Steam` in the `GBE settings` window. It downloads the achievements of the running game from Steam's public `IPlayerService/GetGameAchievements` web API, no Steam account or web API key needed: API names, names and descriptions (hidden ones too), hidden flag, both icons and the global unlock rate.
  - Tick the languages you want, English is always included and the emu's language is preselected.
  - `Write achievements.json and icons` writes `steam_settings/achievements.json` and downloads the icons into `steam_settings/images/`. An existing file is merged (other languages and extra fields like `progress` are kept) and backed up into `GSE Saves/settings_backups/<date>/`.
  - Steam does not publish stats this way, `stats.json` is not touched. Restart the game afterwards.

Tested: download and writing with a standalone self-check (offline and against Steam) and in Teardown.

## `release-2026_12_02-combined`

No changes to the relay protocol at that time (the relay server from `release-2026_12_01-relay-3` kept working until `release-2026_12_10b-combined`).

- **Lobby: former host can rejoin** (behavior described in [Detanup01/gbe_fork#650](https://github.com/Detanup01/gbe_fork/issues/650)): after the host left and another player hosted a new lobby, the former host bounced back into the dead lobby, was kicked (`kick:1`) or got stale game state from the old session. Fixed in the lobby callbacks and in `ISteamNetworkingMessages` (messages of a session are held back until the game accepts it; ended sessions drop their queued messages).
- **Overlay: settings editor** ("GBE settings"): every key of the `configs.*.ini` files with description and default, shows where each value comes from (local_save, local, global, default), edits the list files, zip export/import with preview and compares the settings with a friend.
- **Invites:** hotkey `auto_send_invite_hotkey` (e.g. `ctrl+F8`) sends invites; notification "Invitation sent to ..."; friend context menu "Invite lists" edits `auto_accept_invite.txt` / `auto_send_invite.txt`; `auto_send_invite.txt` now also works when the game invites without a Steam lobby.
- **Bug fixes from a code review:** crashes and memory bugs in gameserver, HTTP, overlay notifications, inventory, voice chat, UGC, ColdClientLoader and others, plus several logic bugs (stats, favorites, networking session info, timeline).

Tested: Teardown with 3 instances on one PC (LAN and relay mode), host leaves and another player hosts. Not tested on separate PCs or across NAT yet.

## `release-2026_12_01-relay-3`

The relay server is now built to serve many players and groups, e.g. as a community relay.

> The relay from this release rejects emulators from older releases ("emulator too old for this relay, please update"). Update the emulator of all players before you update the relay server.

- **Scales with the number of players:** groups (game + room) and steam ids are indexed, so relaying a packet and building a peer list don't depend on the total number of clients. Measured locally with 3000 clients in groups of 32 and 60,000 relayed packets/s: about a third of one CPU core, 5 MB of memory, no loss (the previous relay needed 81% of a core and lost 22% of the packets).
- **No spoofed registrations:** a client has to prove that it receives packets at its address (cookie handshake) before it is registered. Nobody can register with a fake address or abuse the relay to flood someone else.
- **Ids can't be taken over:** every emulator instance has a secret token. A player's id can only move to another address (e.g. after a NAT change) with that token.
- **Limits**, all configurable on the relay: clients in total (`--max-clients`, default 10000), per public IP (`--max-clients-per-ip`, 64), per game + room (`--max-group-size`, 64), bandwidth per client (`--client-rate`, 2048 KB/s) and in total (`--total-rate`), registrations per IP (`--register-rate`, 30/s).
- **Monitoring:** the relay logs a stats line every 60 seconds (clients, groups, traffic, drops).
- **Overlay:** if the relay rejects you, the user info shows why ("room is full", "this id is already in use", ...).

Tested: relay load test (up to 3000 clients, 60,000 packets/s) and checks of all protections and limits, plus the local game scenarios. Not tested in a game over the internet.

## `release-2026_12_01-relay-2`

Robustness fixes from the code review of [Detanup01/gbe_fork#657](https://github.com/Detanup01/gbe_fork/pull/657).

- **Faster disconnect detection:** whether a player is still there now depends on recent traffic instead of "ever received". A player whose game crashed is detected after the normal 20 s timeout (was ~50 s).
- **Bounded memory:** at most ~5 MB of unacknowledged reliable data per player. Further reliable sends fail like a full Steam send buffer instead of growing without limit. Maximum message size is now 16 MiB (was 64 MiB).
- **Safer direct connections:** only a hole punch packet with the player's session can set the direct address. Messages are only delivered if their sender id belongs to the player they came from.
- **Clean resets:** if a KCP stream breaks, both sides restart in sync instead of only one.
- **No stalls from DNS:** the relay address is resolved in the background. If the relay stops answering, it is resolved again, so a relay with a dynamic IP is found again after an address change.
- **Relay server:** a player re-registering from a new address only replaces entries of the same game and room.
- **Overlay crash fixed for release builds:** opening the overlay while another player was in the friends list crashed the game in **release** builds too, not only in debug builds (see the context menu fix in `release-2026_12_01-relay`).

Tested: Teardown with 2 PCs on the same LAN, overlay with a friend in the list (release build).

## `release-2026_12_01-relay`

First release: relay server, relay client in the emulator and the overlay connection display as described in the overview.

Bug fixes:
- **Overlay deadlock:** the render thread called into `Steam_User_Stats` while holding `overlay_mutex` (lock order inversion with `global_mutex`). Fixed, achievement icons are now only loaded with `try_lock`.
- **Crash on game invite:** a `GAME_INVITE` from an unknown player caused a null pointer dereference.
- **Infinite recursion:** `ISteamController::TriggerHapticPulse(uint32 index, ...)` called itself.
- **Crash in the game server:** `SendUserConnectAndAuthenticate` dereferenced a null `pSteamIDUser`.
- **Overlay crash with a friend in the list:** the friends list context menu passed an outdated ImGui flag. ImGui's check is active in debug and release builds, so opening the overlay aborted the game as soon as a friend was shown.

Tested: Teardown with 2 PCs on the same LAN (`[LAN]`) and with one PC on a mobile hotspot (`[Relay]` – hole punching is not possible through the carrier's CGNAT, the relay took over and the game ran without problems). Local tests: relay with hole punching, forced relay, switching relay → LAN without ordering errors, wrong password, separate rooms, killing one player mid-session.
