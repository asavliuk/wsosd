@echo off
chcp 65001 >nul
rem Самоперевірка wsosd: запускати з цієї папки, лог пишеться в test-log.txt
cd /d "%~dp0"
set LOG=%~dp0test-log.txt
echo Самоперевірка wsosd > "%LOG%"
ver >> "%LOG%"
echo.
echo [1/6] юніт-тести
wsosd_tests.exe "%TEMP%" >> "%LOG%" 2>&1 && (echo   OK) || (echo   ПОМИЛКА)
echo [2/6] кодери, доступні на цьому ПК
wsosd.exe --list-encoders >> "%LOG%" 2>&1
type "%LOG%" | findstr /C:"auto ->"
echo [3/6] рендер x264 (процесор)
wsosd.exe -f test-kit\fonts --srt -e libx264 --preset fast --output test-kit\out_x264.mp4 test-kit\AvatarG0001.mp4 >> "%LOG%" 2>&1 && (echo   OK) || (echo   ПОМИЛКА)
echo [4/6] рендер з автовибором кодера (відеокарта, якщо є)
wsosd.exe -f test-kit\fonts --srt --output test-kit\out_auto.mp4 test-kit\AvatarG0001.mp4 >> "%LOG%" 2>&1 && (echo   OK) || (echo   ПОМИЛКА)
echo [5/6] прозорий OSD (ProRes 4444)
wsosd.exe -f test-kit\fonts --mode alpha --output test-kit\out_alpha.mov test-kit\AvatarG0001.osd >> "%LOG%" 2>&1 && (echo   OK) || (echo   ПОМИЛКА)
echo [6/6] замір швидкості (декодування і кожен кодер, 6 с відео)
wsosd.exe --bench test-kit\AvatarG0001.mp4 -f test-kit\fonts --bench-seconds 6 > "%TEMP%\wsosd-bench.txt" 2>&1
type "%TEMP%\wsosd-bench.txt"
type "%TEMP%\wsosd-bench.txt" >> "%LOG%"
echo.
echo Готово. Лог: %LOG%
echo Вихідні відео лежать у test-kit\
pause
