#!/usr/bin/env python3
"""Mirage 2000: send a Kickstart to the board over its serial port (sw/boot/boot.c, "The serial port").
   sw/tools/sendkick.py build/aros/core.kick [SECONDS]     then print what the board says for SECONDS (60)
Start it, then start the machine (load the bitstream, or press reset): it knocks ('K') until the boot
ROM answers. 115200 baud: 1 MB takes about 90 seconds. Windows owns the port (WSL): PowerShell talks."""
import os, re, shutil, subprocess, sys
kick, secs = sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else '60'
tmp = '/mnt/c/temp/mirage2000-send.kick'
shutil.copyfile(kick, tmp)
ps = r'''
(Get-Process -Id $PID).PriorityClass = 'High'      # (the boot ROM listens for 20 ms, however busy the PC is)
$n=(Get-PnpDevice -PresentOnly | Where-Object { $_.InstanceId -match '^FTDIBUS.*VID_0403\+PID_6010.*B\\' } | Select-Object -First 1).FriendlyName -replace '.*\((COM\d+)\).*','$1'
$p=New-Object System.IO.Ports.SerialPort $n,115200,'None',8,'One'; $p.WriteBufferSize=65536; $p.Open(); [void]$p.ReadExisting()
$b=[IO.File]::ReadAllBytes('C:\temp\mirage2000-send.kick'); $s=''; $end=(Get-Date).AddSeconds(180)
while (!$s.Contains('Serial  : send')) {
  if ((Get-Date) -gt $end) { 'the boot ROM never answered'; exit 1 }
  # (a K a millisecond, not back to back: the boot ROM looks at one byte, and would start in the middle of it)
  $p.Write('K'); $w=[Diagnostics.Stopwatch]::StartNew(); while ($w.Elapsed.TotalMilliseconds -lt 1) {}
  $s+=$p.ReadExisting(); if ($s.Length -gt 4000) { $s=$s.Substring($s.Length-100) }
}
"the boot ROM is listening: sending $($b.Length) bytes"
$p.Write([byte[]]@(2),0,1)
for ($i=0; $i -lt $b.Length; $i+=4096) { $p.Write($b,$i,[Math]::Min(4096,$b.Length-$i)) }
$end=(Get-Date).AddSeconds(SECS); while ((Get-Date) -lt $end) { [Console]::Write($p.ReadExisting()); Start-Sleep -Milliseconds 50 }
$p.Close()'''.replace('SECS', secs)
r = subprocess.Popen(['powershell.exe', '-NoProfile', '-Command', ps], stdout=subprocess.PIPE, cwd='/mnt/c')
for line in r.stdout:
    line = line.decode('latin1').replace('\r', '')
    if not line.startswith('Probe'): sys.stdout.write(line); sys.stdout.flush()
