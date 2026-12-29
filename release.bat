@echo off
rem usage: release.bat [version]   e.g. release.bat v0.1.0  ->  POPSoT-v0.1.0-Windows-x64.zip
rem The zip is the portable folder: the exe, recomplauncher.json (RecompLauncher's Easy Setup and settings),
rem an empty assets folder, the mods folder, README.md and the third party notices. No game files, no settings file.
set "GAME_EXE=POPSoT"
set "VERSION=%~1"
if not defined VERSION set "VERSION=dev"
set "ZIP=%GAME_EXE%-%VERSION%-Windows-x64.zip"
cd /d "%~dp0"
set "OUT=out\build\release"
if not exist "%OUT%\%GAME_EXE%.exe" call build.bat || exit /b 1
rem the configure step writes where the SDK is
if not exist "%OUT%\sdk_dir.txt" cmake --preset release >nul || exit /b 1
if not exist "%OUT%\sdk_dir.txt" echo %OUT%\sdk_dir.txt was not written, update the SDK. && exit /b 1
set /p SDK=<out\build\release\sdk_dir.txt
if not exist recomplauncher.json echo recomplauncher.json is missing: every release ships it. && exit /b 1
del /q "%ZIP%" 2>nul
rem an empty assets folder beside the exe, where the game (files or .iso) goes
rd /s /q "%OUT%\release" 2>nul
mkdir "%OUT%\release\assets"
rem the shader seed (seed\shaders.seed and seed\pipelines.seed): shaders and pipelines of a game played before the
rem release, beside the exe, where a new install makes them ready at its first start
set "SEED="
if exist seed\shaders.seed if exist seed\pipelines.seed set "SEED=.\seed\shaders.seed .\seed\pipelines.seed"
rem the mods folder, for the menu's Mods page
7z a "%ZIP%" %SEED% .\mods ".\%OUT%\%GAME_EXE%.exe" .\recomplauncher.json ".\%OUT%\release\assets" .\README.md .\LICENSE "%SDK%\THIRD_PARTY.txt"
