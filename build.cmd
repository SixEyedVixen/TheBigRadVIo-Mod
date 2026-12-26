@echo off
setlocal
cd /d "%~dp0"

if not defined VCToolsInstallDir (
    for /f "usebackq delims=" %%I in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do call "%%I\VC\Auxiliary\Build\vcvars64.bat" >nul
)
if /i not "%VSCMD_ARG_TGT_ARCH%"=="x64" (
    echo Run build.cmd from an x64 Native Tools Command Prompt for Visual Studio.
    exit /b 1
)
set "WINMD=%WindowsSdkDir%UnionMetadata\%WindowsSDKVersion%Windows.winmd"
if not exist "%WINMD%" (
    echo Windows.winmd is missing. Install the Windows SDK matching this build environment.
    exit /b 1
)
set "DOTNETFX=%SystemRoot%\Microsoft.NET\Framework64\v4.0.30319"
set "SOURCES=%CD%\src"
if not exist build\mods mkdir build\mods
pushd build
call :compile "%~1"
set "BUILD_RESULT=%ERRORLEVEL%"
popd
exit /b %BUILD_RESULT%

:compile
rc /nologo /fo TheBigRadVIo.res /i "..\assets" "%SOURCES%\common\TheBigRadVIo.rc" || exit /b 1
lib /nologo /machine:x64 "/def:%SOURCES%\radio-trial\ViceHook.def" /out:ViceHook.lib || exit /b 1
cl /nologo /W4 /EHsc /std:c++17 /O2 /MT /LD "%SOURCES%\radio-trial\RadioTrial.cpp" ViceHook.lib /link /OUT:mods\zTheBigRadVIo.dll xinput.lib user32.lib || exit /b 1
cl /nologo /W4 /EHsc /std:c++17 /O2 /MT /LD /DSPOTIFY_VISE "%SOURCES%\radio-trial\RadioTrial.cpp" "%SOURCES%\vise\ViseHost.cpp" /link /OUT:mods\TheBigRadVIoVise.asi xinput.lib user32.lib || exit /b 1
rem The Windows joystick API runs the old DirectInput inside the game, where it crashed. See SonyPad.h.
dumpbin /nologo /imports mods\zTheBigRadVIo.dll | findstr /i "winmm.dll dinput" && exit /b 1
dumpbin /nologo /imports mods\TheBigRadVIoVise.asi | findstr /i "winmm.dll dinput" && exit /b 1
cl /nologo /c /O2 /MT /TC /w "%SOURCES%\third-party\stb_vorbis.c" /Fostb_vorbis.obj || exit /b 1
cl /nologo /W4 /EHsc /std:c++17 /O2 /MT "%SOURCES%\spatial-radio\SpatialAudio.cpp" stb_vorbis.obj TheBigRadVIo.res /link /OUT:mods\TheBigRadVIoAudio.exe /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup xaudio2.lib mmdevapi.lib ole32.lib runtimeobject.lib mfplat.lib mfreadwrite.lib mfuuid.lib propsys.lib shell32.lib windowscodecs.lib uuid.lib gdi32.lib xinput.lib user32.lib || exit /b 1
"%DOTNETFX%\csc.exe" /nologo /warnaserror /unsafe /target:winexe /optimize+ /platform:x64 /out:mods\TheBigRadVIoMetadata.exe "/win32icon:..\assets\TheBigRadVIo.ico" "/resource:..\assets\TheBigRadVIo.png,TheBigRadVIo.BrandArtwork" "/r:%WINMD%" "/r:%DOTNETFX%\System.Runtime.dll" "/r:%DOTNETFX%\System.Runtime.WindowsRuntime.dll" "/r:%DOTNETFX%\System.Runtime.InteropServices.WindowsRuntime.dll" /r:System.Windows.Forms.dll /r:System.Drawing.dll "%SOURCES%\radio-trial\MediaCard.cs" "%SOURCES%\radio-trial\RadioDesktop.cs" "%SOURCES%\radio-trial\RadioExtras.cs" "%SOURCES%\radio-trial\SettingsWindow.cs" "%SOURCES%\radio-trial\WheelVolume.cs" "%SOURCES%\common\RunnerIdentity.cs" "%SOURCES%\common\Brand.cs" || exit /b 1
copy /y "..\config\TheBigRadVIo.ini" "mods\TheBigRadVIo.ini" >nul || exit /b 1
cl /nologo /EHsc /std:c++17 /O2 /MT "..\tools\verify-vise.cpp" /link /OUT:verify-vise.exe || exit /b 1
verify-vise.exe || exit /b 1
cl /nologo /W4 /EHsc /std:c++17 /O2 /MT "..\tools\verify-metadata.cpp" /link /OUT:verify-metadata.exe || exit /b 1
verify-metadata.exe || exit /b 1
cl /nologo /W4 /EHsc /std:c++17 /O2 /MT "..\tools\verify-personal-radio.cpp" /link /OUT:verify-personal-radio.exe || exit /b 1
verify-personal-radio.exe || exit /b 1
cl /nologo /W4 /EHsc /std:c++17 /O2 /MT "..\tools\verify-controls.cpp" /link /OUT:verify-controls.exe || exit /b 1
(
    echo [Controls]
    echo Enabled=1
    echo NextKey=71
    echo PreviousKey=0
    echo RadioNextPad=32768
    echo RadioPreviousPad=0
    echo PlayPauseKey=75
    echo VolumeUpKey=85
    echo VolumeDownKey=77
    echo PadModifier=512
    echo PlayPausePad=4096
) > controls-custom.ini
verify-controls.exe "%CD%\mods\TheBigRadVIo.ini" "%CD%\controls-custom.ini" || exit /b 1
cl /nologo /W4 /EHsc /std:c++17 /O2 /MT "..\tools\verify-features.cpp" /link /OUT:verify-features.exe || exit /b 1
verify-features.exe || exit /b 1
start "" /wait "mods\TheBigRadVIoMetadata.exe" --self-test
if errorlevel 1 exit /b %ERRORLEVEL%
if /i not "%~1"=="--verify-audio" exit /b 0
cl /nologo /W4 /EHsc /std:c++17 /O2 /MT "..\tools\verify-local.cpp" stb_vorbis.obj /link /OUT:verify-local.exe xaudio2.lib mmdevapi.lib ole32.lib runtimeobject.lib mfplat.lib mfreadwrite.lib mfuuid.lib propsys.lib shell32.lib windowscodecs.lib uuid.lib gdi32.lib xinput.lib user32.lib || exit /b 1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "..\tools\Verify-Audio.ps1"
exit /b %ERRORLEVEL%
