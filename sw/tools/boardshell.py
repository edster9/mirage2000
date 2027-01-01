#!/usr/bin/env python3
"""Mirage 2000: work on the board from the PC, over its serial port (Kickstart core-remote.kick).
   boardshell.py [--kick FILE] STEP...      the steps, in order:
     "some command"     typed at AROS's serial shell; waits for its next prompt (at most 15 s)
     sleep:SECONDS      just listens
     put:FILE:PLACE     a file from the PC onto the board, e.g. put:build/x:SYS:C/x (6 KB/s)
     shot:FILE.png      a picture of the screen, out of the board's memory (Ctrl-P: up to 3 minutes,
                        the board stands still meanwhile)
   --kick FILE: first send this Kickstart (then load the bitstream: the boot ROM asks for it).
   Windows owns the port (WSL): a small PowerShell program passes the bytes both ways."""
import base64, re, shutil, struct, subprocess, sys, threading, time, zlib
PS = r'''
(Get-Process -Id $PID).PriorityClass = 'High'      # (the boot ROM listens for 20 ms, however busy the PC is)
$n=(Get-PnpDevice -PresentOnly | Where-Object { $_.InstanceId -match '^FTDIBUS.*VID_0403\+PID_6010.*B\\' } | Select-Object -First 1).FriendlyName -replace '.*\((COM\d+)\).*','$1'
$p=New-Object System.IO.Ports.SerialPort $n,115200,'None',8,'One'; $p.WriteBufferSize=65536; $p.ReadBufferSize=1048576
$p.Encoding=[Text.Encoding]::GetEncoding(28591)
for ($i=0; !$p.IsOpen; $i++) { try { $p.Open() } catch { if ($i -gt 60) { throw }; Start-Sleep 1 } }   # (another run still has it?)
$in=New-Object IO.StreamReader([Console]::OpenStandardInput()); $line=$in.ReadLineAsync()
while ($true) {
  if ($p.BytesToRead) { [Console]::Write($p.ReadExisting()) }
  if ($line.IsCompleted) {
    $l=$line.Result; if ($l -eq $null) { break }
    if ($l.StartsWith('KNOCK ')) {      # a K a millisecond, until the boot ROM answers. (Not back to back: it looks at
      $w=[Diagnostics.Stopwatch]::StartNew(); $end=1000*[int]$l.Substring(6); $h=''      # one byte, and would start in the middle of it)
      while ($w.ElapsedMilliseconds -lt $end -and !$h.Contains('Serial  : send')) {
        $p.Write([byte[]]@(75),0,1); $t=$w.ElapsedTicks+[Diagnostics.Stopwatch]::Frequency/1000; while ($w.ElapsedTicks -lt $t) {}
        if ($p.BytesToRead) { $x=$p.ReadExisting(); [Console]::Write($x); $h+=$x; if ($h.Length -gt 400) { $h=$h.Substring($h.Length-200) } }
      }
      $line=$in.ReadLineAsync(); continue
    }
    if ($l.StartsWith('FILE ')) { $b=[IO.File]::ReadAllBytes($l.Substring(5)); $p.Write([byte[]]@(2),0,1)
      for ($i=0; $i -lt $b.Length; $i+=4096) { $p.Write($b,$i,[Math]::Min(4096,$b.Length-$i)) } }
    else { $b=[Convert]::FromBase64String($l); $p.Write($b,0,$b.Length) }
    $line=$in.ReadLineAsync()
  } else { Start-Sleep -Milliseconds 5 }
}
$p.Close()'''


class Board:
    def __init__(self):
        self.p = subprocess.Popen(['powershell.exe', '-NoProfile', '-Command', PS], stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE, cwd='/mnt/c')
        self.raw, self.heard = '', ''
        threading.Thread(target=self.listen, daemon=True).start()

    def listen(self):
        while (b := self.p.stdout.read1(65536)):
            # Without the lines of the board's own monitor (boards/tang_console/top.v)
            self.raw += b.decode('latin1').replace('\r', '')
            cut = re.search(r'(P(r(o(b(e[^\n]*)?)?)?)?)?$', self.raw).start()
            text, self.raw = self.raw[:cut], self.raw[cut:]
            self.heard += re.sub(r'Probe locks=[^\n]*\n', '', text)

    def line(self, text):
        self.p.stdin.write((text + '\n').encode()); self.p.stdin.flush()

    def send(self, data):
        self.line(base64.b64encode(data).decode())

    def wait(self, pattern, start, seconds):
        end = time.time() + seconds
        while time.time() < end:
            if (m := re.search(pattern, self.heard[start:])): return m
            time.sleep(0.1)
        return None


def unpack(text, w, h):
    """krnPhoto() (AROS, kernel_console.c): a line of text a line of the screen, base64 of runs."""
    rows, above = [], bytes(3 * w)
    for y, r in enumerate(text.split('\n')[:h]):
        try: r = base64.b64decode(r, validate=True)
        except ValueError: sys.exit(f'a damaged picture: line {y}')
        row, i = b'', 0
        while i < len(r) and len(row) < 3 * w:
            n, kind = (r[i] & 63) + 1, r[i] >> 6; i += 1
            if kind == 0: row += above[len(row):len(row) + 3 * n]                 # as the line above
            elif kind == 1: n = n * 64; row += above[len(row):len(row) + 3 * n]   # the same, 64 at a time
            elif kind == 2: row += row[-3:] * n                                   # as the pixel before
            else: row += r[i:i + 3 * n]; i += 3 * n                               # new ones
        if len(row) != 3 * w: sys.exit(f'a damaged picture: line {y}')
        rows.append(row); above = row
    if len(rows) != h: sys.exit(f'a damaged picture: {len(rows)} of {h} lines')
    return b''.join(rows)


def png(path, w, h, rgb):
    def chunk(kind, data): return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))
    rows = b''.join(b'\0' + rgb[y * w * 3:(y + 1) * w * 3] for y in range(h))
    open(path, 'wb').write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) +
                           chunk(b'IDAT', zlib.compress(rows, 9)) + chunk(b'IEND', b''))


def main():
    steps, board = sys.argv[1:], Board()
    if steps[0] == '--kick':
        shutil.copyfile(steps[1], '/mnt/c/temp/mirage2000-send.kick')
        board.line('KNOCK 180')
        if not board.wait('Serial  : send', 0, 185):
            sys.exit('the boot ROM never answered; the last heard: ' + repr(board.heard[-3000:]))
        print('the boot ROM is listening', flush=True)
        board.line(r'FILE C:\temp\mirage2000-send.kick')
        if not board.wait(r'> $', len(board.heard), 180): print('no prompt yet')
        steps = steps[2:]
        print(board.heard[-600:], flush=True)
    for s in steps:
        at = len(board.heard)
        if s.startswith('sleep:'):
            time.sleep(float(s[6:]))
        elif s.startswith('shot:'):
            board.send(b'\x10')
            m = board.wait(r'(?s)\[photo\] (\d+) (\d+)\n(.*?)\[photo\] end', at, 400)
            if not m: sys.exit('no picture came; the last heard: ' + board.heard[-200:])
            w, h = int(m[1]), int(m[2])
            png(s[5:], w, h, unpack(m[3], w, h))
            print(f'{s[5:]}: {w} x {h}', flush=True)
            continue
        elif s.startswith('put:'):              # (AROS's arch/all-native/econsole: ECON:file)
            _, file, place = s.split(':', 2)
            data = open(file, 'rb').read()
            board.send(f'copy ECON:file {place} DIRECT\r'.encode())
            if not board.wait(r'\[file\]', at, 15): sys.exit('the board takes no files: ' + board.heard[at:])
            board.send(f'{len(data):08x}{data.hex()}{sum(data):08x}'.encode())
            board.wait(r'\n[^\n]*> $', at + 20, 15 + len(data) / 5000)
        else:
            board.send(s.encode('latin1') + b'\r')
            board.wait(r'\n[^\n]*> $', at + len(s), 15)
        print(board.heard[at:], end='', flush=True)
    board.p.stdin.close()


main()
