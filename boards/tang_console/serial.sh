#!/usr/bin/env bash
# Mirage 2000 — what the board says on its serial port (115200 baud), for N seconds.
#   boards/tang_console/serial.sh [SECONDS] [COMn]
# The BL616 makes two ports; ours is the second ("B"), the higher number.
cd /mnt/c
timeout $(( ${1:-5} + 20 )) powershell.exe -NoProfile -Command "
\$n='${2:-}'; if (!\$n) { \$n=(Get-PnpDevice -PresentOnly | Where-Object { \$_.InstanceId -match '^FTDIBUS.*VID_0403\+PID_6010.*B\\\\' } | Select-Object -First 1).FriendlyName -replace '.*\((COM\d+)\).*','\$1' }
if (!\$n) { 'no serial port: is the board connected?'; exit 1 }
\$p=New-Object System.IO.Ports.SerialPort \$n,115200,'None',8,'One'; \$p.Open()
\$end=(Get-Date).AddSeconds(${1:-5}); while ((Get-Date) -lt \$end) { [Console]::Write(\$p.ReadExisting()); Start-Sleep -Milliseconds 50 }; \$p.Close()" 2>&1 | tr -d '\r'
