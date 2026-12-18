@echo off
cd /d "%~dp0"
"..\llvm-mingw\bin\windres.exe" src\cabalign.rc -O coff -o cabalign_res.o || (echo BUILD FAILED & exit /b 1)
"..\llvm-mingw\bin\clang++.exe" -std=c++20 -O2 -shared -static -o CabAlign.dll src\cabalign.cpp cabalign_res.o -I"..\openxr-sdk\include" -lwinmm -lgdi32 -lole32 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers
if errorlevel 1 (echo BUILD FAILED) else (echo BUILD OK)
