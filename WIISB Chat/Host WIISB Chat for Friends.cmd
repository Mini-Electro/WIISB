@echo off
title WIISB Chat - hosting for friends
cd /d "%~dp0"
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\Host-ForFriends.ps1"
pause
