@ECHO Off
SETLOCAL
CD /D "%~dp0"
if exist game.iso (
"C:\joengine\Emulators\yabause\yabause.exe" -a -i game.iso
) else (
echo Please compile first !
)
