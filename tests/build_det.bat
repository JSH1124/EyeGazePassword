@echo off
setlocal
rem ============================================================
rem  EyeGazePassword test build script (ASCII only / CRLF)
rem  Override with env vars: OPENCV_DIR, OPENCV_VER
rem ============================================================
if "%OPENCV_DIR%"=="" set "OPENCV_DIR=C:\opencv\build"
if "%OPENCV_VER%"=="" set "OPENCV_VER=4120"

rem ---- locate Visual Studio via vswhere (handles custom install drives) ----
set "VCVARS="
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if exist "%VSWHERE%" (
  for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -prerelease -property installationPath`) do (
    if exist "%%i\VC\Auxiliary\Build\vcvarsall.bat" set "VCVARS=%%i\VC\Auxiliary\Build\vcvarsall.bat"
  )
)
if not defined VCVARS for %%v in (
  "%ProgramFiles%\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvarsall.bat"
  "%ProgramFiles%\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvarsall.bat"
  "%ProgramFiles%\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvarsall.bat"
  "%ProgramFiles(x86)%\Microsoft Visual Studio\2019\Community\VC\Auxiliary\Build\vcvarsall.bat"
) do if exist %%v if not defined VCVARS set "VCVARS=%%~v"
if not defined VCVARS (
  echo [ERROR] vcvarsall.bat not found. Install "Desktop development with C++".
  exit /b 1
)
call "%VCVARS%" x64 >nul 2>&1
if errorlevel 1 ( echo [ERROR] vcvarsall failed & exit /b 1 )
pushd "%~dp0"
if not exist "obj_" mkdir "obj_"
set "LIBS=%OPENCV_DIR%\x64\vc16\lib"
if not exist "%LIBS%\opencv_world%OPENCV_VER%.lib" if exist "%OPENCV_DIR%\x64\vc17\lib\opencv_world%OPENCV_VER%.lib" set "LIBS=%OPENCV_DIR%\x64\vc17\lib"
if not exist "%LIBS%\opencv_world%OPENCV_VER%.lib" if exist "%OPENCV_DIR%\x64\vc15\lib\opencv_world%OPENCV_VER%.lib" set "LIBS=%OPENCV_DIR%\x64\vc15\lib"
if not exist "%LIBS%\opencv_world%OPENCV_VER%.lib" (
  echo [ERROR] opencv_world%OPENCV_VER%.lib not found under "%OPENCV_DIR%\x64\vc*\lib"
  echo         set OPENCV_DIR to your OpenCV build folder, e.g.
  echo         set OPENCV_DIR=D:\opencv\build ^&^& set OPENCV_VER=490
  popd & exit /b 1
)
echo [OK] vcvars: %VCVARS%
echo [OK] libs  : %LIBS%

set "IMG=%~1"
if "%IMG%"=="" set "IMG=%~dp0..\_envcheck\lena.jpg"
if not exist "%IMG%" (
  echo [SKIP] no face image supplied, detector test skipped.
  echo        usage: tests\build_det.bat path\to\a\face\photo.jpg
  popd & exit /b 0
)
echo === compiling test_detector ===
cl /nologo /std:c++17 /EHsc /utf-8 /W3 test_detector.cpp ..\src\EyeDetector.cpp ..\src\GazeMapper.cpp -I"%OPENCV_DIR%\include" /Fe:test_detector.exe /Fo:obj_\ /link /LIBPATH:"%LIBS%" opencv_world%OPENCV_VER%.lib > det_out.txt 2>&1
if errorlevel 1 ( echo COMPILE_FAILED & type det_out.txt & popd & exit /b 2 )
if exist "%LIBS%\..\bin\opencv_world%OPENCV_VER%.dll" copy /y "%LIBS%\..\bin\opencv_world%OPENCV_VER%.dll" . >nul 2>&1
test_detector.exe "%IMG%" "%~dp0..\data\haarcascades"

set RC=%ERRORLEVEL%
echo === exit=%RC% ===
popd
exit /b %RC%
