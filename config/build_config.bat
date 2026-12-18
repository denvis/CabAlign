@echo off
rem Builds CabAlignConfig.exe next to CabAlign.ini with the C# compiler that ships with Windows (.NET Framework 4).
setlocal
set CSC=%WINDIR%\Microsoft.NET\Framework64\v4.0.30319\csc.exe
if not exist "%CSC%" set CSC=%WINDIR%\Microsoft.NET\Framework\v4.0.30319\csc.exe
if not exist "%CSC%" (echo csc.exe not found & exit /b 1)
"%CSC%" /nologo /target:winexe /optimize+ /out:"%~dp0..\CabAlignConfig.exe" /r:System.Windows.Forms.dll /r:System.Drawing.dll /win32icon:"%~dp0CabAlign.ico" /resource:"%~dp0..\docs\logo.png",CabAlign.logo.png "%~dp0CabAlignConfig.cs"
if errorlevel 1 (echo BUILD FAILED & exit /b 1)
echo BUILD OK
