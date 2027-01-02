@echo off
if not "%~1"=="run" (
  cmd /k ""%~f0" run"
  exit /b
)
cd /d "%~dp0"
if not exist "native\Vareon.cpp" (
  echo Source files not found. Right-click the zip, choose Extract All, then run build.cmd from the extracted folder.
  exit /b 1
)
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VS="
if exist "%VSWHERE%" for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
if not defined VS goto notools
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul
pushd native
set "V=1.92.1"
if not exist "imgui-%V%" (
  curl -L -o imgui.zip https://github.com/ocornut/imgui/archive/refs/tags/v%V%.zip
  tar -xf imgui.zip
)
set "I=imgui-%V%"
if not exist "minhook-1.3.4" (
  curl -L -o minhook.zip https://github.com/TsudaKageyu/minhook/archive/refs/tags/v1.3.4.zip
  tar -xf minhook.zip
)
set "M=minhook-1.3.4"
if not exist gameinput (
  curl -L -o gameinput.zip https://www.nuget.org/api/v2/package/Microsoft.GameInput/2.0.26100.5334
  mkdir gameinput
  tar -xf gameinput.zip -C gameinput
)
set "E=entt-fe8d7d78c4823e8a66a050bf86f5c6318cf76ce7"
if not exist "%E%" (
  curl -L -o entt.zip https://github.com/skypjack/entt/archive/fe8d7d78c4823e8a66a050bf86f5c6318cf76ce7.zip
  tar -xf entt.zip
)
cl /nologo /LD /MT /EHsc /O2 /std:c++20 /I%I% /I%I%\backends /Igameinput\native\include /I%M%\include /I%E%\src Vareon.cpp sdk\sdk.cpp sdk\world.cpp features\capes.cpp features\cosmetics_page.cpp features\command_hotkeys.cpp features\zoom.cpp features\game_icon.cpp %M%\src\hook.c %M%\src\buffer.c %M%\src\trampoline.c %M%\src\hde\hde64.c %I%\imgui.cpp %I%\imgui_draw.cpp %I%\imgui_tables.cpp %I%\imgui_widgets.cpp %I%\backends\imgui_impl_dx12.cpp user32.lib advapi32.lib d3d12.lib dxgi.lib d3dcompiler.lib windowsapp.lib ole32.lib shell32.lib windowscodecs.lib gameinput\native\lib\x64\GameInput.lib /Fe:Vareon.dll
if errorlevel 1 goto failed
popd
if "%~2"=="installer" goto installer
dotnet run --project src/Vareon.App -p:Platform=x64
goto :eof
:installer
set "ISCC="
for %%d in ("%ProgramFiles%" "%ProgramFiles(x86)%" "%LOCALAPPDATA%\Programs") do for %%v in (6 7) do if exist "%%~d\Inno Setup %%v\ISCC.exe" set "ISCC=%%~d\Inno Setup %%v\ISCC.exe"
if not defined ISCC goto noinno
if exist dist\app rmdir /s /q dist\app
dotnet publish src/Vareon.App -c Release -r win-x64 --self-contained true -p:Platform=x64 -o dist\app
if errorlevel 1 goto nopackage
"%ISCC%" installer\vareon.iss
if errorlevel 1 goto nopackage
echo Done: dist\vareonclient-0.19pre.exe
exit /b 0
:noinno
echo Inno Setup 6 or 7 not found. Install it from https://jrsoftware.org/isdl.php
exit /b 1
:nopackage
echo The installer was not built. Send the errors shown here.
exit /b 1
:notools
echo C++ tools not found. Install "Desktop development with C++" in the Visual Studio Installer.
exit /b 1
:failed
popd
echo Vareon.dll failed to build. Send the errors shown here.
exit /b 1
