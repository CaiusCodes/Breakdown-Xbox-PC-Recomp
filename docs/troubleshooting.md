# Troubleshooting

Help for the less common problems. For installing and playing, see the [README](../README.md).

## Setup won't accept my copy

Only **Breakdown (USA)** is supported. Region-free, HDD-ready and other copies patched by a dump or region tool are accepted, as long as the game itself is the USA release. The Japanese release is not accepted yet.

A disc image (`.iso`, a full disc dump or an xiso) or a folder of extracted game files both work. A folder needs `default.xbe` and the `romdata` and `stream` folders.

On Windows, run **Check my Breakdown copy.bat** from the Breakdown folder (or `Breakdown.exe --check-copy`) and pick your game folder (the one with `default.xbe`). It writes `Breakdown-copy-check.txt` on your Desktop, saying which release and version your copy is. It only reads your files. Attach that file if you report the problem.

## Linux

- **Importing without a desktop:** setup needs a window. From a terminal you can also import directly with `./Breakdown --import /path/to/your/copy`. On a Steam Deck, see [Steam Deck setup](steam-deck.md).
- **Importing a different copy:** delete `resources/game` in the Breakdown folder and launch again.
- **Crash details:** run `./Breakdown` from a terminal to see a crash's call stack. The log has it too.

## Reopening setup on Windows

Hold **Shift** while launching `Breakdown.exe`, or start it with `--setup`. Setup also opens once by itself after an update, to prepare the new version.

## Uneven motion at 60 FPS

60 FPS is perfectly even on a 60, 120, 180 or 240 Hz display, or any display with G-Sync or FreeSync. At other rates, such as 100, 144 or 165 Hz, frames can't all show for the same time. Turn on variable refresh, set your display to 60 or 120 Hz, or choose **Fullscreen** in **F1 → Display** and a refresh rate marked "smooth 60".

## Windows SmartScreen warning

The executable isn't signed, so SmartScreen may warn about it. Choose **More info → Run anyway**. Only download Breakdown from the [official releases page](https://github.com/CaiusCodes/Breakdown-Xbox-PC-Recomp/releases).

## Where things are kept

Everything lives inside the Breakdown folder:

| Folder | Contents |
|---|---|
| `resources/game` | Your imported game |
| `resources/settings` | `settings.toml` |
| `resources/saves` | Saved games, unless you chose another folder in setup (Windows) |
| `resources/logs` | Logs (`breakdown.log` is the latest), crash dumps and F8 bug marks |
| `resources/runtime` | The compiler and the game code built on your PC |
| `licenses` | Licences of the included software |

## Reporting a problem

Press **F8** the moment something goes wrong. It saves a screenshot, the area, your position and the last few seconds of input to `resources/logs/bugs`, and marks the moment in the log. Mark as many as you like and keep playing.

- **Windows:** close the game and run **Make a problem report.bat**. It saves `Breakdown-report-<date>-<time>.zip` on your Desktop with your logs, bug marks, the newest crash dumps, `settings.toml` and a short system summary. It also works after a crash or freeze.
- **Linux:** close the game and zip the `resources/logs` folder.

Then [open a GitHub Issue](https://github.com/CaiusCodes/Breakdown-Xbox-PC-Recomp/issues), describe what happened and attach the ZIP. Nothing is ever sent automatically.

For a picture that looks wrong, turn on **F1 → Game → Detailed bug captures** before pressing F8. Each press then also saves a full capture of that frame (about 100 MB) so it can be traced. Turn it off again when you're done.
