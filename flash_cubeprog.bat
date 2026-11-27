@echo off
chcp 936 >nul
title 烧录 第四次作业（CubeProgrammer + ST-Link）
cd /d "D:\STM32_Projects\hw4"

set CLI=C:\ST\STM32CubeIDE_2.2.0\STM32CubeIDE\plugins\com.st.stm32cube.ide.mcu.externaltools.cubeprogrammer.win32_2.2.500.202603051304\tools\bin\STM32_Programmer_CLI.exe
set ELF=build\Debug\led-0.elf

echo ============================================================
echo   第四次作业 · 舵机 PWM · 烧录
echo   工程: %CD%
echo   固件: %ELF%
echo ============================================================
echo.

if not exist "%ELF%" (
  echo [x] 找不到固件，先在 CLion 里点 构建 -- 重新构建项目
  pause
  exit /b 1
)

"%CLI%" -c port=SWD freq=1000 -d "%ELF%" -v -rst

echo.
if errorlevel 1 (
  echo [x] 烧录失败
  echo     1^) ST-Link 是否插稳（设备管理器要能看到 STM32 STLink）
  echo     2^) SWD 4 针是否接对：3.3 / DIO / CLK / GND
) else (
  echo [ok] 烧录完成并校验通过
  echo      正常现象：舵机按 0-45-90-135-180 度转动，每点停 1 秒
  echo                OLED 显示 ANGLE / CCR / PULSE
)
echo.
pause
