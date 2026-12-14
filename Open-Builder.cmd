@echo off
node "%~dp0tools\serve-builder.cjs" --open
if errorlevel 1 pause
