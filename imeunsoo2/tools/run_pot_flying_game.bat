@echo off
setlocal
cd /d "%~dp0.."
set "TCL_LIBRARY=C:\stm32cube_ascii\python_tcl\tcl8.6"
set "TK_LIBRARY=C:\stm32cube_ascii\python_tcl\tk8.6"
python tools\pot_flying_game.py --port COM5 --baud 115200 --no-music --invert-light
