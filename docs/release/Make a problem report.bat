@echo off
rem Saves a problem report zip on your Desktop: the logs, the newest crash dumps, settings.toml and info.txt.
rem Run it after a bug (F8 marks it in game), a crash or a freeze.
cd /d "%~dp0"
echo Saving a problem report, this takes a few seconds ...
start "" /wait "%~dp0Breakdown.exe" --save-report
if errorlevel 1 (
    echo The report could not be saved. Send the files in resources\logs instead.
    explorer "%~dp0resources\logs"
) else (
    echo Saved on your Desktop as Breakdown-report-^<date^>-^<time^>.zip. Send that file.
    explorer shell:Desktop
)
pause
