@echo off
echo Building SpotifyNowBar.exe (Native C++20 / Direct2D / WinRT SMTC)...
g++ -O3 -s -std=c++20 -mwindows -municode SpotifyNowBar.cpp -o SpotifyNowBar.exe ^
  -ld2d1 -ldwrite -lwindowscodecs -lwinhttp -lbcrypt -lws2_32 -lole32 -loleaut32 ^
  -luuid -lshell32 -ldwmapi -lcomctl32 -lgdi32 -luser32 -ladvapi32 -lshlwapi ^
  -static -static-libgcc -static-libstdc++
if %errorlevel% neq 0 (
    echo Build failed!
    pause
    exit /b 1
)
echo Build succeeded: SpotifyNowBar.exe
pause
