# ReShadows: Tenchu, Shadow Assassins sul tuo PC

[English](README.md) · [Français](README.fr.md) · [Deutsch](README.de.md) · [Español](README.es.md) · **Italiano**

[![Support on Ko-fi](https://img.shields.io/badge/Ko--fi-support%20the%20project-FF5E5B?logo=ko-fi&logoColor=white)](https://ko-fi.com/gomualbe)
[![Latest release](https://img.shields.io/github/v/release/gomualbe/reshadows?include_prereleases&label=download)](https://github.com/gomualbe/reshadows/releases)

**ReShadows** esegue **Tenchu: Shadow Assassins** (PSP, Europa) in modo nativo su Steam Deck, Linux, Windows e Mac. È
una ricompilazione statica: il codice del gioco viene tradotto in C e compilato sul tuo computer, non emulato.
Prendi la tua copia del gioco, apri il launcher e gioca.

> **Ti piace il progetto?** È gratuito e lo faccio nel tempo libero. Un caffè su
> [Ko-fi](https://ko-fi.com/gomualbe) aiuta a portarlo avanti. Grazie a chi ci [sostiene](SUPPORTERS.md)!

> **Stato: lavoro in corso.** La prima missione è stata giocata dall'inizio alla fine su Steam Deck e
> Windows, e il salvataggio funziona. Le altre missioni non sono ancora state verificate, quindi possono esserci bug.

## Cosa ottieni

- **Una sola finestra**: un launcher a schermo intero che avvia il gioco al suo interno.
- **Qualsiasi controller**, con ogni pulsante rimappabile, inclusi i pulsanti posteriori di Steam Deck (L4, L5, R4, R5).
- **Icone dei tasti giuste per il tuo controller**: Xbox, PlayStation, Nintendo, Steam Deck o tastiera.
- **Grafica 3D più nitida**: risoluzione interna superiore e widescreen (16:9, 21:9) con il renderer GPU.
- **Il launcher funziona con tutto**: pad, tastiera, mouse, trackpad e touch.
- **Cinque lingue**, per il launcher e per il gioco: inglese, francese, tedesco, spagnolo, italiano.

Ti serve il tuo dump della UMD **europea** (**ULES01237**) come `.iso`, `.cso`, `.zso` o `.chd`. Le altre
regioni non funzionano. I pacchetti non contengono dati del gioco né codice del gioco: il launcher lo genera dalla tua copia, una volta sola.
Ci vuole meno di un minuto su un PC veloce e di più su Steam Deck, e si ripete dopo alcuni aggiornamenti.

## Per chi gioca

### Steam Deck e Linux

1. Scarica `ReShadows-v<version>-Linux-x64.AppImage` e rendilo eseguibile (Proprietà > Permessi).
2. Aprilo. Su Steam Deck puoi aggiungerlo a Steam come gioco non-Steam.
3. Scegli **Gioca** e seleziona la tua copia. La prima volta, i file del gioco vengono copiati da lì.

L'AppImage richiede glibc 2.38 o successiva (SteamOS 3.7, Ubuntu 24.04 o più recenti).

### Windows

1. Scarica `ReShadows-v<version>-Windows-x64.zip` ed estrailo in una cartella in cui puoi scrivere.
2. Apri `reshadows.exe`.
3. Scegli **Gioca** e seleziona la tua copia.

### macOS

Per Mac con Apple silicon (M1 o successivo), macOS 11 o successivo.

1. Scarica `ReShadows-v<version>-macOS-arm64.zip`, estrailo e sposta **ReShadows** in Applicazioni.
2. Aprilo. L'app non è notarizzata da Apple, quindi macOS la blocca al primo avvio: apri Impostazioni di Sistema > Privacy e Sicurezza, premi **Apri comunque** accanto a ReShadows e conferma.
3. Scegli **Gioca** e seleziona la tua copia.

Su Mac è stato provato solo l'inizio della missione 1.

### RecompLauncher

ReShadows può essere installato anche tramite [RecompLauncher](https://recomplauncher.com): ogni pacchetto include `recomplauncher.json`. RecompLauncher controlla la tua copia, configura il gioco e fa un backup dei tuoi salvataggi. «Gioca» avvia il gioco direttamente, e le impostazioni si trovano nella pagina del gioco. Dopo un aggiornamento la configurazione non richiede più la tua copia.

### Aiuto

Controlli, cartelle dei dati e risoluzione dei problemi sono in [packaging/README.txt](packaging/README.txt), disponibile anche all'interno di ogni pacchetto.

## Versioni

| Versione | Novità |
|----------|--------|
| **v0.1.3** | Funzionano anche le copie compresse: `.chd`, `.cso` e `.zso`, oltre a `.iso`. |
| v0.1.2 | Dal launcher si può sostenere il progetto: un riquadro Ko-fi con codice QR. README in cinque lingue. |
| v0.1.1 | RecompLauncher: «Gioca» avvia il gioco direttamente, impostazioni nella pagina del gioco, aggiornamenti senza `.iso`. |
| v0.1.0 | Prima versione pubblica: missione 1 giocabile dall'inizio alla fine. |

Tutti i download: https://github.com/gomualbe/reshadows/releases

## Crediti

- [psprecomp](https://github.com/sp00nznet/psprecomp) (MIT) di sp00nznet e dei suoi
  [collaboratori](third_party/psprecomp/CONTRIBUTORS.md): il ricompilatore statico PSP e il runtime.
- [SDL](https://libsdl.org), [stb_truetype](https://github.com/nothings/stb), [Inter](https://rsms.me/inter/) e
  [FFmpeg](https://ffmpeg.org).

Licenza: [MIT](LICENSE). Licenze di terze parti: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). Tenchu è un
marchio registrato dei suoi proprietari; questo progetto non è affiliato a loro né approvato da loro.
