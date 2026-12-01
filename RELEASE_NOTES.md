# GBE Relay – internet multiplayer without port forwarding

Based on `dev` of [Detanup01/gbe_fork](https://github.com/Detanup01/gbe_fork) (state after `release-2026_09_27`, including PR #642).

This release adds **NAT hole punching with a relay server fallback** to the emulator. Players can connect over the internet without anyone forwarding ports on their router or using a VPN – the same approach Steam itself uses (direct connection when possible, otherwise through a relay).

## Changes since `release-2026_12_01-relay`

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
- Arguments: `--port`, `--password` (optional, clients with a wrong password are rejected), `--verbose`.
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
- This release: Teardown with 2 PCs on the same LAN, overlay with a friend in the list (release build). Relay/P2P over the internet was not tested again with the review fixes.

## Limitations
- No encryption – the relay and the network can see the game traffic.
- No rate limiting in the relay server.
- IPv4 only.
- Only traffic sent through the Steam networking interfaces goes through the relay. Games that connect to an IP address by themselves (e.g. dedicated servers) still need a reachable address.
- The relay's UDP port must be open in the server firewall for all players (including changing mobile IPs).
