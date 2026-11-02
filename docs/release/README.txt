Breakdown - native PC version (unofficial)
==========================================

This is a native Windows version of Namco's Breakdown (original Xbox, 2004), made by static recompilation.
It contains no game code and no game files. You need your own copy of the original Xbox game.

First start
-----------
1. Extract this folder anywhere you can write to (not Program Files). No installation, no admin rights.
2. Start Breakdown.exe. The setup window opens on its Game tab.
3. Choose (or drop on the window) your game, either
     - a disc image made from your original disc (.iso: a full disc dump or an xiso), or
     - the folder with the extracted game files (default.xbe and the romdata and stream folders).
   A copy beside the folder is found by itself. It is checked on the spot: Breakdown (USA) is the release this
   version supports. Your own image or folder is only read, never changed.
4. Tick the extras you want (fullscreen, a desktop shortcut, 60 fps gameplay, mouse look, deleting the compiler
   afterwards) and press Play.
5. The Prepare tab copies the game into resources\game and builds the game code for your PC from your copy (about a
   minute; this happens once). Then the Play tab shows your setup and the controls: press Play.

Later starts go straight into the game. After an update the setup window opens once more to rebuild the game code.

Keys
----
F1      settings: display, resolution, V-Sync, frame-rate limit, render scale, texture filtering, FPS counter,
        60 fps gameplay, mouse look and sensitivity, and every key and mouse button (Controls)
F3      saves a thread dump to the log (for bug reports)
Controller: any XInput/SDL controller, as on the Xbox. Hold Back and press Start for the settings (A changes,
        B closes).
Keyboard and mouse (defaults, all rebindable in F1 > Controls):
  WASD move, mouse look (or IJKL), left click attack 1, right click attack 2, middle click or Enter lock-on,
  Backspace cancel, E access, Q change weapon, Space jump, G grenade, Left Shift guard, C or Left Ctrl crouch,
  arrows or the mouse wheel D-pad (the wheel moves through menus and changes weapon), Esc pause (Start), Tab Back.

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
