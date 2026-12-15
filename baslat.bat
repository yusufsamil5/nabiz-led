@echo off
cd /d "%~dp0"
title Nabiz LED
if not exist "sistem\baslat.ps1" (
  echo Once zip dosyasini bir klasore cikart.
  pause
  exit /b
)
powershell -NoProfile -ExecutionPolicy Bypass -File "sistem\baslat.ps1"
pause
