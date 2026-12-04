@setlocal & call "%~dp0env.bat" >nul || exit /b 1
@cd /d "%~dp0..\firmware\build" && openocd -f board/esp32s3-builtin.cfg -c "program_esp_bins . flasher_args.json verify reset exit"
