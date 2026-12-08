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
4. Tick the extras you want (fullscreen, a desktop shortcut, 100% completion, skip the intro, the language). Saves go
   to resources\saves; "Game saves > Browse" keeps them and your user data in another folder instead. Press Play.
   Mouse look is on; the frame rate, mouse look and the infinite health cheat are in F1.
5. The Prepare tab copies the game into resources\game and builds the game code for your PC from your copy (about a
   minute; this happens once). Then the Play tab shows your setup and the controls: press Play.

Later starts go straight into the game. After an update the setup window opens once more to rebuild the game code.
To change the setup's extras later, hold Shift while starting Breakdown.exe (or start it with --setup).

Picture and smoothness
----------------------
The game starts as the Xbox showed it: render resolution 640 x 480 (the Xbox's own), 4:3, no anti-aliasing, at your
display's native resolution. F1 changes any of it. F1 > Graphics > Render resolution draws at 1.5, 2 or 3 times the
Xbox's resolution; above your display's resolution it is supersampling, which smooths edges further, and Auto draws as
many pixels as the picture gets on your screen. Anti-aliasing (FXAA or SMAA), sharpening and texture filtering
(sharper floors and walls at an angle) are on the same page.
Widescreen: F1 > Display > Aspect ratio > Fit screen shows more of the scene at the sides on a wide screen (16:9,
16:10, 21:9 ultrawide, up to 32:9), nothing stretched; menus and movies stay 4:3 in the middle, and
F1 > Display > HUD position keeps the HUD at the screen edges or in the middle. Use render
resolution Auto with it on an ultrawide, since a fixed size is widened from a 4:3 image.
The game runs at 30 fps as on the Xbox; F1 > Display > Frame rate (or the installer's extras) switches it to
60 fps at the same game speed. 60 fps is perfectly even on a 60, 120, 180 or 240 Hz display, or any display with
G-Sync or FreeSync. At other rates (100, 144, 165 Hz) frames can't all show for the same time; set Windows to 120 Hz
or 60 Hz, or pick Fullscreen in F1 > Display and a refresh rate marked "smooth 60".

Keys
----
F1      settings, in a panel down the left of the screen, on four pages: Display (mode, resolution, aspect
        ratio, field of view, V-Sync, frame rate, FPS counter), Graphics (render resolution, filtering,
        anti-aliasing, sharpening, glow, motion blur, ghost image, gun smoke, brightness), Game (language,
        intro, extras, cheats) and Controls (mouse look and every key and mouse button). The line at the
        bottom explains the setting under the mouse.
F3      saves a thread dump to the log (for bug reports)
F8      marks a bug: saves a picture, where you are and what you pressed (see Reporting a problem)
        F1 also has Report a problem and Check for updates under its pages, and the version at the bottom
Controller: any XInput/SDL controller, as on the Xbox. Hold Back and press Start for the settings (A changes,
        B closes, LB and RB change the page).
Keyboard and mouse (defaults, all rebindable in F1 > Controls):
  WASD move, mouse look (or IJKL), left click attack 1, right click attack 2, middle click or Enter lock-on,
  Backspace cancel, E access, Q change weapon, Space jump, G grenade, Left Shift guard, C or Left Ctrl crouch,
  arrows or the mouse wheel D-pad (the wheel moves through menus and changes weapon), Esc pause (Start), Tab Back.

Folders
-------
resources\game       your imported game (delete it to run the setup again)
resources\settings   settings.toml
resources\saves      saved games and user data (the console hard disk), unless the setup chose another folder
resources\logs       logs and crash dumps: breakdown.log is this session's, breakdown.1.log to breakdown.4.log
                     the four before it; CrashDumps keeps the newest five
resources\runtime    the compiler and the game code built on your PC
licenses             licences of the included software

Reporting a problem
-------------------
Play testing: when something goes wrong (you fall through a floor, get stuck, a picture looks wrong), press F8 at
once. It saves a picture of that moment and a note of the area, your position and facing, and the last few
seconds of buttons, into resources\logs\bugs, and marks the moment in the log. Keep playing; mark as many as you
like. Then open F1, type what happened in "What happened?" (one line per bug is fine), and press Report a problem.
F1 > Report a problem saves a zip on your Desktop (Breakdown-report-<date>-<time>.zip) with the logs, the newest
crash dumps, settings.toml and a short info.txt (version, Windows, CPU and graphics card), then shows it in Explorer
and opens the project's issues page. Describe what happened there and attach the zip. Nothing is sent by itself.
If the game crashed or froze, start "Make a problem report.bat" in this folder instead: it saves the same zip on your
Desktop. After a crash a message box says where the log and crash dump were saved.
The log (resources\logs\breakdown.log) lists Windows, the CPU, the graphics card and its driver, the displays, the
settings, each controller plugged in, and any warnings and errors; a crash adds the crash address and call stack.

Testing other areas
-------------------
F1 > Game > Level select picks an area (in story order); quit to the title and choose New Game to start there.
The story state is a new game's, so an area can look emptier than when you reach it by playing. It is off again at
the next start. F1 > Game > Infinite health helps to get around.

Updates
-------
F1 > Check for updates looks for a newer release on the project's GitHub page. Update downloads it, closes the game
and opens the setup, which builds the game code for the new version. Your game, saves, settings and logs stay as they
are. You can also update by hand: extract the new zip over this folder.

Breakdown is a trademark of Bandai Namco Entertainment. This project is not affiliated with or endorsed by Bandai
Namco or Microsoft.
