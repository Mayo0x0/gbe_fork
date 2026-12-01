# GBE Relay – Internet-Multiplayer ohne Port-Forwarding

Basiert auf `dev` von [Detanup01/gbe_fork](https://github.com/Detanup01/gbe_fork) (Stand nach `release-2026_09_27`, inkl. PR #642).

Dieser Release erweitert den Emulator um **NAT Hole Punching mit Relay-Server als Fallback**. Spieler können sich damit über das Internet verbinden, ohne dass jemand Ports im Router freigeben oder ein VPN nutzen muss – nach demselben Prinzip wie Steam selbst (direkte Verbindung, wenn möglich, sonst über einen Relay).

## Neue Features

### Relay-Server (`tools/relay`)
- Neues Kommandozeilen-Tool `gbe_relay_x64` / `gbe_relay_x32` (Windows und Linux), enthalten im Paket unter `tools/relay/`.
- Läuft auf einem öffentlich erreichbaren Rechner (z. B. VPS), nur **ein UDP-Port** nötig (Standard `27999`).
- Parameter: `--port`, `--password` (optional, Clients mit falschem Passwort werden abgewiesen), `--verbose`.
- Spieler werden nach **AppID + optionalem Raum** gruppiert; nur Spieler derselben Gruppe sehen sich.
- Teilt jedem Client seine öffentliche Adresse und die Adressen (öffentlich + lokal) der anderen Spieler mit und leitet Daten weiter, wenn keine direkte Verbindung möglich ist.

### Relay-Client im Emulator
- Registriert sich beim Relay und baut zu jedem Mitspieler eine Verbindung auf:
  1. **LAN** – wird ein Spieler im lokalen Netz gefunden, läuft alles wie bisher über TCP.
  2. **P2P** – UDP Hole Punching an die öffentliche und lokale Adresse; klappt das, gehen die Daten direkt.
  3. **Relay** – funktioniert Hole Punching nicht (z. B. Mobilfunk/CGNAT, symmetrisches NAT), läuft der Verkehr über den Relay-Server.
- Daten fließen sofort über den Relay und wechseln automatisch auf den direkten Weg, sobald das Hole Punching gelingt. Fällt der direkte Weg aus, geht es nahtlos über den Relay weiter.
- Zuverlässige Nachrichten nutzen [KCP](https://github.com/skywind3000/kcp) (MIT, v1.7) über UDP, unzuverlässige Pakete gehen als einfache UDP-Datagramme.
- **Reihenfolge garantiert:** Pro Spieler wird für zuverlässige Nachrichten immer nur ein Weg genutzt. Ein Wechsel von Relay/KCP auf LAN-TCP passiert erst, wenn alle KCP-Daten bestätigt sind – Nachrichten können sich nicht überholen.
- Relay-Pakete nutzen denselben UDP-Socket wie die LAN-Erkennung und sind voll kompatibel mit Spielern ohne Relay-Konfiguration.
- Relay- und Peer-Adressen werden automatisch durch die LAN-only-Netzwerk-Hooks der Experimental-Builds gelassen.

### Overlay (Experimental-Build)
- **Verbindungsart pro Freund** in der Freundesliste: farbiges `[LAN]` (grün), `[P2P]` (blau) oder `[Relay]` (orange) mit Tooltip.
- **Relay-Status in „Toggle User Info“:** Server, Raum, eigene öffentliche Adresse, Anzahl Mitspieler und davon per P2P verbunden – bzw. warum keine Verbindung besteht (`connecting...`, `rejected, wrong password?`, `server address not resolved`).

## Konfiguration

In `steam_settings/configs.main.ini` **jedes** Spielers (siehe auch `steam_settings.EXAMPLE/configs.main.EXAMPLE.ini`):

```ini
[main::connectivity]
relay_server=relay.example.com:27999
relay_room=meinraum
relay_password=geheim
```

| Schlüssel | Beschreibung |
|---|---|
| `relay_server` | Adresse des Relay-Servers `host:port` (Port optional, Standard `27999`). Leer = Relay aus. |
| `relay_room` | Optionaler Raumname, nur Spieler mit gleichem Raum (und gleichem Spiel) sehen sich. |
| `relay_password` | Optional, nötig wenn der Relay mit `--password` gestartet wurde. |

Relay starten:

```
gbe_relay_x64 --port 27999 --password geheim
```

Diagnose: Die Umgebungsvariable `GBE_RELAY_FORCE_RELAY=1` deaktiviert Hole Punching, sodass alles über den Relay läuft. Die Debug-Builds protokollieren Registrierung, Mitspieler und direkte Verbindungen im `STEAM_LOG_*.log`. Details: `tools/relay/README.relay.md`.

## Bugfixes
- **Overlay-Deadlock:** Der Render-Thread rief unter `overlay_mutex` in `Steam_User_Stats` auf (Lock-Order-Inversion mit `global_mutex`). Behoben, Achievement-Icons werden nur noch per `try_lock` geladen.
- **Absturz bei Spieleinladung:** `GAME_INVITE` von einem unbekannten Spieler führte zu einem Null-Pointer-Zugriff.
- **Endlosrekursion:** `ISteamController::TriggerHapticPulse(uint32 index, ...)` rief sich selbst auf.
- **Absturz im Gameserver:** `SendUserConnectAndAuthenticate` dereferenzierte einen Null-Pointer `pSteamIDUser`.
- **Overlay-Assert in Debug-Builds:** Das Kontextmenü der Freundesliste übergab ein veraltetes ImGui-Flag und brach ab, sobald ein Freund angezeigt wurde.

## Getestet
- Teardown mit 2 PCs: im selben LAN (`[LAN]`) und mit einem PC über Mobilfunk-Hotspot (`[Relay]`, Hole Punching durch CGNAT nicht möglich – Relay übernimmt, Spiel lief problemlos).
- Lokale Tests: Relay mit Hole Punching, erzwungener Relay, Wechsel Relay → LAN ohne Reihenfolgefehler, falsches Passwort, getrennte Räume.

## Einschränkungen
- Keine Verschlüsselung – Relay und Netzwerk können den Spielverkehr sehen.
- Kein Rate Limiting im Relay-Server.
- Nur IPv4.
- Nur Verkehr über die Steam-Netzwerk-Interfaces läuft über den Relay. Spiele, die selbst direkt eine IP ansprechen (z. B. dedizierte Server), brauchen weiterhin eine erreichbare Adresse.
- Der UDP-Port des Relays muss in der Server-Firewall für alle Mitspieler (auch wechselnde Mobilfunk-IPs) freigegeben sein.
