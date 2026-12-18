@echo off
rem Build allegrexrecomp and regenerate C from original_assets\PSP_GAME_SYSDIR_BOOT.BIN into build\gen
cd /d "%~dp0.."
call scripts\vsenv.cmd cmake -S third_party\psprecomp -B build\tool -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang-cl >nul || exit /b 1
call scripts\vsenv.cmd cmake --build build\tool --target allegrexrecomp || exit /b 1
build\tool\tools\allegrexrecomp\allegrexrecomp.exe emit original_assets\PSP_GAME_SYSDIR_BOOT.BIN build\gen ts --base 0x08804000 --hints config\hints.toml %*
