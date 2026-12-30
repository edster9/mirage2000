#!/usr/bin/env python3
"""Mirage 2000: commands to the board monitor (sw/monitor/monitor.S) over the board's serial port.
   boards/tang_console/monitor.py "r 00000000" "w 00000000 12345678" "m 00000000 00001000 00000001"
WAIT=60: seconds to wait for each answer (8; a long memory test needs more).
Windows owns the port (WSL): the talking is done by PowerShell."""
import os, re, subprocess, sys
cmds = sys.argv[1:]
ps = r'''
$n=(Get-PnpDevice -PresentOnly | Where-Object { $_.InstanceId -match '^FTDIBUS.*VID_0403\+PID_6010.*B\\' } | Select-Object -First 1).FriendlyName -replace '.*\((COM\d+)\).*','$1'
$p=New-Object System.IO.Ports.SerialPort $n,115200,'None',8,'One'; $p.Open(); Start-Sleep -Milliseconds 100; [void]$p.ReadExisting()
foreach ($c in @(CMDS)) {
  $p.Write($c); $s=''; $end=(Get-Date).AddSeconds(TIMEOUT)
  while ((Get-Date) -lt $end) { $s+=$p.ReadExisting(); if ($s.Contains('>')) { break }; Start-Sleep -Milliseconds 5 }
  $dead = !$s.Contains('>'); if ($dead) { $s+=' [no answer: the CPU is stuck]' }
  Write-Output ($c + ' -> ' + $s.Replace("`r",'').Replace("`n",' ').Replace('>','').Trim())
  if ($dead) { break }
}
$p.Close()'''
ps = ps.replace('CMDS', ','.join("'%s'" % c.replace("'", '') for c in cmds)).replace('TIMEOUT', os.environ.get('WAIT', '8'))
r = subprocess.run(['powershell.exe', '-NoProfile', '-Command', ps], capture_output=True, text=True, cwd='/mnt/c')
out = re.sub(r'\s*Probe locks=\w+ run=\w ddr3=\w cpu=\w rom=\w+ \w+ chips=\w+ \w+', '', r.stdout.replace('\r', ''))  # (the probe's lines, while a command runs)
sys.stdout.write(out); sys.stderr.write(r.stderr[:600])
