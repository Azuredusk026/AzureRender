@echo off
setlocal
call "%~dp0EmberGrove\start-game.cmd" --set runtime.maxFrameRate=120
exit /b %errorlevel%
