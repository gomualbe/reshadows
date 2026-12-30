# ReShadows: Tenchu, Shadow Assassins auf deinem PC

[English](README.md) · [Français](README.fr.md) · **Deutsch** · [Español](README.es.md) · [Italiano](README.it.md)

[![Support on Ko-fi](https://img.shields.io/badge/Ko--fi-support%20the%20project-FF5E5B?logo=ko-fi&logoColor=white)](https://ko-fi.com/gomualbe)
[![Latest release](https://img.shields.io/github/v/release/gomualbe/reshadows?include_prereleases&label=download)](https://github.com/gomualbe/reshadows/releases)

**ReShadows** lässt **Tenchu: Shadow Assassins** (PSP, Europa) nativ auf Steam Deck, Linux, Windows und Mac laufen. Es handelt sich um eine statische Rekompilierung: Der Code des Spiels wird nach C übersetzt und auf deinem Computer kompiliert, nicht emuliert. Nimm deine eigene Kopie des Spiels, öffne den Launcher und spiel los.

> **Gefällt dir das Projekt?** Es ist kostenlos und in meiner Freizeit entstanden. Ein Kaffee auf
> [Ko-fi](https://ko-fi.com/gomualbe) hält es am Laufen. Danke an unsere [Unterstützer](SUPPORTERS.md)!

> **Status: in Arbeit.** Die erste Mission wurde vom Anfang bis zum Ende auf Steam Deck und
> Windows gespielt, und das Speichern funktioniert. Die anderen Missionen wurden noch nicht überprüft, es kann also Fehler geben.

## Das bekommst du

- **Ein Fenster**: ein Vollbild-Launcher, der das Spiel im selben Fenster startet.
- **Jeder Controller**, jede Taste frei belegbar, auch die Rücktasten des Steam Deck (L4, L5, R4, R5).
- **Tastenanzeigen, die zu deinem Pad passen**: Xbox, PlayStation, Nintendo, Steam Deck oder Tastatur.
- **Schärferes 3D**: höhere interne Auflösung und Widescreen (16:9, 21:9) mit dem GPU-Renderer.
- **Der Launcher funktioniert mit allem**: Pad, Tastatur, Maus, Trackpad und Touch.
- **Fünf Sprachen**, für den Launcher und das Spiel: Englisch, Französisch, Deutsch, Spanisch, Italienisch.

Du brauchst deinen eigenen Dump der **europäischen** UMD (**ULES01237**) als `.iso`, `.cso`, `.zso` oder `.chd`. Keine andere
Region funktioniert. Die Pakete enthalten keine Spieldaten und keinen Code des Spiels: Den erzeugt der Launcher einmalig aus deiner Kopie. Das dauert unter einer Minute auf einem schnellen PC und länger auf einem Steam Deck, und nach manchen Updates noch einmal.

## Für Spieler

### Steam Deck und Linux

1. Lade `ReShadows-v<version>-Linux-x64.AppImage` herunter und mache es ausführbar (Eigenschaften > Berechtigungen).
2. Öffne es. Auf dem Steam Deck kannst du es als Nicht-Steam-Spiel zu Steam hinzufügen.
3. Wähle **Spielen** und dann deine Kopie. Beim ersten Mal werden die Spieldateien daraus kopiert.

Das AppImage benötigt glibc 2.38 oder neuer (SteamOS 3.7, Ubuntu 24.04 oder neuer).

### Windows

1. Lade `ReShadows-v<version>-Windows-x64.zip` herunter und entpacke es an einen Ort, an dem du Schreibrechte hast.
2. Öffne `reshadows.exe`.
3. Wähle **Spielen** und dann deine Kopie.

### macOS

Für Macs mit Apple Silicon (M1 oder neuer), macOS 11 oder neuer.

1. Lade `ReShadows-v<version>-macOS-arm64.zip` herunter, entpacke es und verschiebe **ReShadows** in den Programme-Ordner.
2. Öffne es. Die App ist nicht von Apple notarischt, daher blockiert macOS sie beim ersten Mal: Öffne Systemeinstellungen > Datenschutz & Sicherheit, klicke neben ReShadows auf **Trotzdem öffnen** und bestätige.
3. Wähle **Spielen** und dann deine Kopie.

Auf einem Mac wurde bisher nur der Anfang von Mission 1 getestet.

### RecompLauncher

ReShadows kann auch über [RecompLauncher](https://recomplauncher.com) installiert werden: Jedes Paket enthält eine `recomplauncher.json`. RecompLauncher prüft deine Kopie, richtet das Spiel ein und sichert deine Spielstände. „Spielen“ startet das Spiel direkt, und die Einstellungen befinden sich auf der Seite des Spiels. Nach einem Update braucht die Einrichtung deine Kopie nicht mehr.

### Hilfe

Steuerung, Datenordner und Fehlerbehebung findest du in [packaging/README.txt](packaging/README.txt), ebenfalls in jedem Paket enthalten.

## Versionen

| Version | Was ist neu |
|---------|------------|
| **v0.1.3** | Auch komprimierte Kopien funktionieren: `.chd`, `.cso` und `.zso`, neben `.iso`. |
| v0.1.2 | Im Launcher kannst du das Projekt unterstützen: mit einem Ko-fi-Feld samt QR-Code. READMEs in fünf Sprachen. |
| v0.1.1 | RecompLauncher: „Spielen“ öffnet das Spiel direkt, Einstellungen auf der Spielseite, Updates ohne die `.iso`. |
| v0.1.0 | Erste öffentliche Veröffentlichung: Mission 1 von Anfang bis Ende spielbar. |

Alle Downloads: https://github.com/gomualbe/reshadows/releases

## Danksagung

- [psprecomp](https://github.com/sp00nznet/psprecomp) (MIT) von sp00nznet und seinen
  [Mitwirkenden](third_party/psprecomp/CONTRIBUTORS.md): der PSP-Static-Recompiler und die Laufzeitumgebung.
- [SDL](https://libsdl.org), [stb_truetype](https://github.com/nothings/stb), [Inter](https://rsms.me/inter/) und
  [FFmpeg](https://ffmpeg.org).

Lizenz: [MIT](LICENSE). Lizenzen von Drittanbietern: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). Tenchu ist eine
Marke seiner Eigentümer; dieses Projekt ist weder mit ihnen verbunden noch von ihnen unterstützt.
