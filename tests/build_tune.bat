@echo off
setlocal
call "D:\Program Files\Microsoft Visual Studio\18\Insiders\VC\Auxiliary\Build\vcvarsall.bat" x64 >nul 2>&1
pushd "%~dp0"
cl /nologo /std:c++17 /EHsc /utf-8 /W3 tune_face.cpp -I"C:\opencv\build\include" /Fe:tune_face.exe /Fo:obj_\ /link /LIBPATH:"C:\opencv\build\x64\vc16\lib" opencv_world4120.lib > tune_out.txt 2>&1
if errorlevel 1 ( echo COMPILE_FAILED & type tune_out.txt & popd & exit /b 2 )
copy /y "C:\opencv\build\x64\vc16\bin\opencv_world4120.dll" . >nul
popd
