@echo off
rem Writes what release your Breakdown copy is (region, version, build date, fingerprints) to Breakdown-copy-check.txt
rem on your Desktop and opens it. Pick your game folder, the one with default.xbe in it. It only reads your files.
start "" "%~dp0Breakdown.exe" --check-copy
