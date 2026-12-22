@echo off
rem Runs the tests and the tutorials and writes what they say to results.txt.
cd /d "%~dp0"
set PRISMA_TEST_LOG=1
ver > results.txt
powershell -NoProfile -Command "Get-CimInstance Win32_VideoController | ForEach-Object { $_.Name + ', driver ' + $_.DriverVersion }" >> results.txt

call :run test_free_ranges.exe
call :run test_null_driver.exe
call :run test_hlsl.exe
call :run tutorial_06_hlsl.exe d3d12 frames 120 save
for %%b in (d3d12 vulkan gl) do (
    for %%t in (01_triangle 02_quad 03_texture 04_animate 05_cube) do (
        call :run tutorial_%%t.exe %%b frames 120 save
    )
)
echo.
echo Done: results.txt and the .ppm pictures are in this folder.
pause
goto :eof

:run
echo %*
echo === %* >> results.txt
%* >> results.txt 2>&1
echo exit %errorlevel% >> results.txt
goto :eof
