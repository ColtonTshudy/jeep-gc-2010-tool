@echo off
:: Activates the repo-local ESP-IDF environment (idf.py, toolchains) in a
:: cmd.exe session:   tools\env.bat
::
:: VS Code's CMake Tools also runs this (see .vscode/cmake-kits.json) to get
:: the environment for configuring and building firmware/.

:: export.bat refuses to run when it thinks it is inside Git Bash/MSYS.
set "MSYSTEM="

for %%I in ("%~dp0..") do set "_JGC_ROOT=%%~fI"
set "IDF_TOOLS_PATH=%_JGC_ROOT%\.espressif"
call "%_JGC_ROOT%\sdk\esp-idf\export.bat"
set "_JGC_EXIT=%ERRORLEVEL%"
set "_JGC_ROOT="
exit /b %_JGC_EXIT%
