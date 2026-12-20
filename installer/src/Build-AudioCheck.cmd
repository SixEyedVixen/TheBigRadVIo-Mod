@echo off
setlocal
if not defined VCToolsInstallDir (
    for /f "usebackq delims=" %%I in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do call "%%I\VC\Auxiliary\Build\vcvars64.bat" >nul
)
if /i not "%VSCMD_ARG_TGT_ARCH%"=="x64" exit /b 1
cl /nologo /W4 /EHsc /std:c++17 /O2 /MT "%~dp0AudioCheck.cpp" "%~4" "%~dp4stb_vorbis.obj" /I "%~1" /Fo:"%~2\AudioCheck.obj" /link /OUT:"%~3" xaudio2.lib mmdevapi.lib ole32.lib runtimeobject.lib mfplat.lib mfreadwrite.lib mfuuid.lib propsys.lib shell32.lib windowscodecs.lib uuid.lib gdi32.lib xinput.lib user32.lib
exit /b %ERRORLEVEL%
