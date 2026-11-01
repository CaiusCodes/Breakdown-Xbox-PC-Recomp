Breakdown - native PC version (unofficial)
==========================================

This is a native Windows version of Namco's Breakdown (original Xbox, 2004), made by static recompilation.
It contains no game code and no game files. You need your own copy of the original Xbox game.

First start
-----------
1. Extract this folder anywhere you can write to (not Program Files). No installation, no admin rights.
2. Start Breakdown.exe.
3. The setup screen asks for your game: choose (or drop on the window) either
     - a disc image made from your original disc (.iso: a full disc dump or an xiso), or
     - the folder with the extracted game files (default.xbe and the romdata and stream folders).
   It checks that it is Breakdown (USA), the release this version supports, then copies the game into
   resources\game. Your own image or folder is only read, never changed.
4. The game code is then built for your PC from your copy (about a minute; this happens once), and the game starts.

Later starts go straight into the game.

Keys
----
F1      settings: display mode, resolution, V-Sync, frame-rate limit, render scale, texture filtering,
        FPS counter and diagnostics
F3      saves a thread dump to the log (for bug reports)
Controller: any XInput/SDL controller. Keyboard: Enter Start, Backspace Back, arrows D-pad, Space/Z A,
Esc/X B, C X, V Y (test mapping; a full keyboard and mouse scheme is planned).

Folders
-------
resources\game       your imported game (delete it to run the setup again)
resources\settings   settings.toml
resources\saves      saved games (the console hard disk)
resources\logs       logs and crash dumps: attach breakdown.log to bug reports
resources\runtime    the compiler and the game code built on your PC
licenses             licences of the included software

Breakdown is a trademark of Bandai Namco Entertainment. This project is not affiliated with or endorsed by Bandai
Namco or Microsoft.
