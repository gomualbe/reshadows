ReShadows
Tenchu: Shadow Assassins (PSP, Europe) as a native PC game
==========================================================

This is a work in progress. Please expect bugs, and report the ones you find.

REQUIREMENTS
- Your own dump of the European UMD (ULES01237), as an .iso, .cso, .zso or .chd file. No other
  region works.
- Windows 10 version 1903 or later (64-bit), or Linux with glibc 2.38 or later (64-bit),
  or a Mac with Apple silicon and macOS 11 or later.
- About 1.5 GB free for the files copied from your dump, whatever its size.

FIRST RUN
1. Unzip the package into a folder you can write to (Windows), or make the AppImage executable (Linux),
   or move ReShadows to Applications (Mac).
2. Open reshadows.exe, the AppImage, or ReShadows. The Mac app is not notarized by Apple, so macOS stops it the first
   time: open System Settings > Privacy & Security, press "Open Anyway" next to ReShadows, and confirm.
3. Choose "Gioca" (Play) and pick your dump. Its files are copied once.
4. Choose "Gioca" again whenever you want to play.

RECOMPLAUNCHER
ReShadows can be installed with RecompLauncher (https://recomplauncher.com). It asks for your dump, sets the
game up, starts it directly and backs up your saves. Everything stays in the game's folder.

WHERE YOUR FILES ARE
- Saves (savedata), settings.cfg, controls.cfg and reshadows.log:
    Windows  %APPDATA%\gomualbe\ReShadows
    Linux    ~/.local/share/gomualbe/ReShadows
    Mac      ~/Library/Application Support/gomualbe/ReShadows
- The game's files, copied from your dump:
    Windows  the "work" folder beside reshadows.exe
    Linux    ~/.local/share/gomualbe/ReShadows/work
    Mac      ~/Library/Application Support/gomualbe/ReShadows/work
- With RecompLauncher: "recompdata" in the game's folder (saves are in recompdata/user/savedata).

DEFAULT CONTROLS
PSP            Controller           Keyboard
Cross          bottom button        K
Circle         right button         L
Square         left button          J
Triangle       top button           I
L              L1 / L2              Q
R              R1 / R2              E
Start          Start / Menu         Enter
Select         Select / View        Backspace
Analog stick   left stick           W A S D
D-pad          D-pad                Arrow keys
Pause menu     R3 or Guide          Esc (*)

(*) Esc works while you play with the keyboard. With a controller it is ignored, because Steam sends it along
with Start.

Change any of them in "Comandi" (Controls), from the main menu or the pause menu. Each action takes two
controller buttons and one key. Steam Deck back buttons can be used too.

TROUBLESHOOTING
- The first setup also builds the game for your PC. It can take a few minutes; if you close ReShadows, Play
  starts it again. If it fails, reshadows.log says why: check the free disk space (about 1.5 GB).
- "Questa non è Tenchu: Shadow Assassins europea": the file is another game or another region.
- "Il file scelto è danneggiato o incompleto": the file cannot be read to its end. Copy it again, or dump your UMD again.
- Slow or wrong picture: in "Grafica" (Graphics) change "Rendering" between Software and GPU (OpenGL).
- No music and no movies: the FFmpeg libraries that ship beside the program are missing.
- Anything else: open an issue and attach reshadows.log. https://github.com/gomualbe/reshadows/issues

SUPPORT
ReShadows is free. If you like it, you can support it at https://ko-fi.com/gomualbe

CREDITS AND LEGAL
Built on psprecomp by sp00nznet (MIT). ReShadows is under the MIT license: see LICENSE.txt. Other licenses are
in THIRD_PARTY_NOTICES.txt. No game data and no code of the game is included: the launcher builds
it on your PC from your own copy. Tenchu is a trademark of its owners; this project is not affiliated with or
endorsed by them.

IN ITALIANO
Serve la tua copia europea del gioco (ULES01237) in formato .iso, .cso, .zso o .chd. Apri ReShadows, scegli "Gioca" e
selezionala: i file vengono copiati e il gioco costruito per il tuo PC, una volta sola (può servire qualche minuto). I tasti si cambiano in "Comandi". Il menu di pausa si apre con R3,
Guide o Esc. Per segnalare un problema allega reshadows.log.
