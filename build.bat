@echo off
rem ===========================================================================
rem  KangarooGUI - Win32 GUI + CUDA build script (MSVC 2022 + CUDA toolkit)
rem  Usage:  build.bat          (builds bin\KangarooGUI.exe)
rem          build.bat test     (builds and runs the self-test)
rem ===========================================================================
setlocal EnableExtensions
cd /d "%~dp0"

rem ---- locate Visual Studio (vcvars64.bat) ---------------------------------
set "VSDIR="
if exist "%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" (
  for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
)
if not defined VSDIR (
  if exist "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" set "VSDIR=C:\Program Files\Microsoft Visual Studio\2022\Community"
)
if not defined VSDIR (
  echo ERROR: Visual Studio 2022 with C++ tools was not found.
  exit /b 1
)
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 (
  echo ERROR: failed to initialize MSVC environment.
  exit /b 1
)

rem ---- locate CUDA toolkit -------------------------------------------------
if defined CUDA_PATH if not exist "%CUDA_PATH%\bin\nvcc.exe" set "CUDA_PATH="
if not defined CUDA_PATH (
  for /d %%d in ("C:\Program Files\NVIDIA GPU Computing Toolkit\CUDA\v*") do (
    if exist "%%d\bin\nvcc.exe" set "CUDA_PATH=%%d"
  )
)
if not defined CUDA_PATH (
  echo ERROR: CUDA toolkit was not found. Install CUDA or set CUDA_PATH.
  exit /b 1
)
echo Using CUDA: %CUDA_PATH%

if not exist obj mkdir obj
if not exist bin mkdir bin

set "INC=-I"%~dp0src" -I"%~dp0lib" -I"%~dp0lib\GPU" -I"%CUDA_PATH%\include""
set "CFLAGS=/nologo /std:c++17 /EHsc /O2 /MD /utf-8 /wd4828 /DWIN64 /D_CRT_SECURE_NO_WARNINGS /DNOMINMAX /W3"

echo [1/3] compiling C++ sources...
cl %CFLAGS% %INC% /c "%~dp0src\EC.cpp"        /Fo"%~dp0obj\EC.obj"        || goto :fail
cl %CFLAGS% %INC% /c "%~dp0src\Rng.cpp"       /Fo"%~dp0obj\Rng.obj"       || goto :fail
cl %CFLAGS% %INC% /c "%~dp0src\I18n.cpp"      /Fo"%~dp0obj\I18n.obj"      || goto :fail
cl %CFLAGS% %INC% /c "%~dp0src\CpuJumper.cpp" /Fo"%~dp0obj\CpuJumper.obj" || goto :fail
cl %CFLAGS% %INC% /c "%~dp0src\Solver.cpp"    /Fo"%~dp0obj\Solver.obj"    || goto :fail
cl %CFLAGS% %INC% /c "%~dp0src\Selftest.cpp"  /Fo"%~dp0obj\Selftest.obj"  || goto :fail
cl %CFLAGS% %INC% /c "%~dp0src\GuiMain.cpp"   /Fo"%~dp0obj\GuiMain.obj"   || goto :fail

echo [2/3] compiling lib/Int + Random + Timer...
cl %CFLAGS% %INC% /c "%~dp0lib\Int.cpp"       /Fo"%~dp0obj\Int.obj"       || goto :fail
cl %CFLAGS% %INC% /c "%~dp0lib\IntMod.cpp"    /Fo"%~dp0obj\IntMod.obj"    || goto :fail
cl %CFLAGS% %INC% /c "%~dp0lib\IntGroup.cpp"  /Fo"%~dp0obj\IntGroup.obj"  || goto :fail
cl %CFLAGS% %INC% /c "%~dp0lib\Random.cpp"    /Fo"%~dp0obj\Random.obj"    || goto :fail
cl %CFLAGS% %INC% /c "%~dp0lib\PRND\mersenne-twister.cpp" /Fo"%~dp0obj\mersenne-twister.obj" || goto :fail
cl %CFLAGS% %INC% /c "%~dp0lib\Timer.cpp"     /Fo"%~dp0obj\Timer.obj"     || goto :fail
cl %CFLAGS% %INC% /c "%~dp0lib\SerialPort.cpp" /Fo"%~dp0obj\SerialPort.obj" || goto :fail

echo [3/3] compiling CUDA kernel...
"%CUDA_PATH%\bin\nvcc.exe" -O3 -std=c++17 -DWIN64 -D_CRT_SECURE_NO_WARNINGS -DNOMINMAX ^
  -I"%~dp0src" -I"%~dp0lib" -I"%~dp0lib\GPU" ^
  -gencode arch=compute_75,code=sm_75 -gencode arch=compute_75,code=compute_75 ^
  -Xcompiler "/EHsc /O2 /MD /utf-8" ^
  -c "%~dp0src\GpuEngine.cu" -o "%~dp0obj\GpuEngine.obj" || goto :fail

echo linking...
link /NOLOGO /OUT:"%~dp0bin\KangarooGUI.exe" /SUBSYSTEM:WINDOWS /MACHINE:X64 ^
  "%~dp0obj\EC.obj" "%~dp0obj\Rng.obj" "%~dp0obj\I18n.obj" "%~dp0obj\CpuJumper.obj" "%~dp0obj\Solver.obj" ^
  "%~dp0obj\Selftest.obj" "%~dp0obj\GuiMain.obj" "%~dp0obj\GpuEngine.obj" ^
  "%~dp0obj\Int.obj" "%~dp0obj\IntMod.obj" "%~dp0obj\IntGroup.obj" ^
  "%~dp0obj\Random.obj" "%~dp0obj\mersenne-twister.obj" ^
  "%~dp0obj\Timer.obj" "%~dp0obj\SerialPort.obj" ^
  "%CUDA_PATH%\lib\x64\cudart.lib" ^
  user32.lib gdi32.lib comctl32.lib advapi32.lib bcrypt.lib ^
  || goto :fail

echo.
echo BUILD OK: %~dp0bin\KangarooGUI.exe
if /i "%~1"=="test" (
  echo Running self-test...
  pushd "%~dp0bin"
  KangarooGUI.exe --selftest
  set "RC=%ERRORLEVEL%"
  popd
  type "%~dp0bin\selftest_report.txt"
  exit /b %RC%
)
exit /b 0

:fail
echo.
echo BUILD FAILED
exit /b 1
