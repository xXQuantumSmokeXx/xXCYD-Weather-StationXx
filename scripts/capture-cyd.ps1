# CYD-Weather panel capture without pyserial.
# Sends the firmware's 'S' command, reads the 76,800-byte RGB332 frame over
# serial, and writes a PNG. Use this when `python -m pip install pyserial` is
# not available for screenshot.py.
param(
    [string]$Port   = 'COM10',
    [string]$Screen = '',        # '0','1','2','3','A'(settings),'B'(news),'C'(almanac),'D'(map) …
    [string]$Out    = 'capture.png'
)

$ErrorActionPreference = 'Stop'
$W = 320; $H = 240; $TOTAL = $W * $H

if (-not [System.IO.Path]::IsPathRooted($Out)) {
    $Out = Join-Path (Get-Location) $Out
}

$sp = New-Object System.IO.Ports.SerialPort $Port, 115200, 'None', 8, 'One'
$sp.ReadTimeout  = 3000
$sp.WriteTimeout = 5000
$sp.DtrEnable = $false          # keep the board out of reset
$sp.RtsEnable = $false

$sp.Open()
try {
    Start-Sleep -Milliseconds 250
    $sp.DiscardInBuffer()

    if ($Screen -eq 'L') {
        # Splash art: the capture build redraws it into the sprite on 'L'.
        $sp.Write('L')
        Start-Sleep -Milliseconds 400
    } elseif ($Screen) {
        $sp.Write($Screen)
        Start-Sleep -Milliseconds 900
        $sp.DiscardInBuffer()
    }

    if ($Screen -ne 'L') { $sp.Write('S') }

    # Wait for the "RGB332:" prelude (HEAP:… may come first).
    $tail    = ''
    $deadline = (Get-Date).AddSeconds(25)
    $found   = $false
    while ((Get-Date) -lt $deadline) {
        try { $b = $sp.ReadByte() } catch { continue }
        if ($b -lt 0) { continue }
        $tail += [char]$b
        if ($tail.EndsWith('RGB332:')) { $found = $true; break }
        if ($tail.Length -gt 64) { $tail = $tail.Substring($tail.Length - 32) }
        if ($tail -match 'OOM:') { throw "device ran out of RAM for the capture sprite: $tail" }
    }
    if (-not $found) { throw "no RGB332: marker from device (prelude: '$tail')" }

    # Exactly one frame, chunked — byte-at-a-time reads lose data at 115200.
    $data = New-Object byte[] $TOTAL
    $got  = 0
    $t0   = Get-Date
    while ($got -lt $TOTAL -and ((Get-Date) - $t0).TotalSeconds -lt 40) {
        $n = $sp.Read($data, $got, $TOTAL - $got)
        if ($n -gt 0) { $got += $n }
    }
    if ($got -lt $TOTAL) { throw "transfer stalled at $got/$TOTAL bytes" }
}
finally {
    $sp.Close()
}

# RGB332 -> BGR24 top-down BMP
$rowBytes = $W * 3
$pixels   = New-Object byte[] ($rowBytes * $H)
for ($i = 0; $i -lt $TOTAL; $i++) {
    $c  = $data[$i]
    $r3 = ($c -shr 5) -band 7
    $g3 = ($c -shr 2) -band 7
    $b2 = $c -band 3
    $o  = [math]::Floor($i / $W) * $rowBytes + ($i % $W) * 3   # [int] rounds in PS
    $pixels[$o    ] = ($b2 -shl 6) -bor ($b2 -shl 4) -bor ($b2 -shl 2) -bor $b2
    $pixels[$o + 1] = ($g3 -shl 5) -bor ($g3 -shl 2) -bor ($g3 -shr 1)
    $pixels[$o + 2] = ($r3 -shl 5) -bor ($r3 -shl 2) -bor ($r3 -shr 1)
}

$hdr = New-Object byte[] 54
$hdr[0] = 0x42; $hdr[1] = 0x4D                                    # "BM"
[BitConverter]::GetBytes([int](54 + $pixels.Length)).CopyTo($hdr, 2)
[BitConverter]::GetBytes([int]54).CopyTo($hdr, 10)                # pixel data offset
[BitConverter]::GetBytes([int]40).CopyTo($hdr, 14)                # BITMAPINFOHEADER
[BitConverter]::GetBytes([int]$W).CopyTo($hdr, 18)
[BitConverter]::GetBytes([int](-$H)).CopyTo($hdr, 22)             # negative = top-down
[BitConverter]::GetBytes([int16]1).CopyTo($hdr, 26)               # planes
[BitConverter]::GetBytes([int16]24).CopyTo($hdr, 28)              # bpp

$bmp = Join-Path $env:TEMP 'cyd-capture.bmp'
$fs = [System.IO.File]::Create($bmp)
$fs.Write($hdr, 0, 54)
$fs.Write($pixels, 0, $pixels.Length)
$fs.Close()

Add-Type -AssemblyName System.Drawing
$img = [System.Drawing.Image]::FromFile($bmp)
$img.Save($Out, [System.Drawing.Imaging.ImageFormat]::Png)
$img.Dispose()
Remove-Item $bmp -Force

Write-Output "saved $Out"
