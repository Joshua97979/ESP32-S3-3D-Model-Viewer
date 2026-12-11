@echo off
cd /d "%~dp0"
python "convert_frames.py" ".\Output" "\jpgs" 60
pause