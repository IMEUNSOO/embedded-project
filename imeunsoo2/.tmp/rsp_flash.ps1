$ErrorActionPreference = 'Stop'

$server = "$env:LOCALAPPDATA\stm32cube\bundles\stlink-gdbserver\7.13.0+st.3\bin\ST-LINK_gdbserver.exe"
$cp = "$env:LOCALAPPDATA\stm32cube\bundles\programmer\2.22.0+st.1\bin"
$binPath = (Resolve-Path 'build\DebugAscii\imeunsoo2.bin').Path
$log = '.tmp\stlink_rsp_flash.log'

Remove-Item -LiteralPath $log -ErrorAction SilentlyContinue

$fw = [System.IO.File]::ReadAllBytes($binPath)
$origLen = $fw.Length
if (($fw.Length % 2) -ne 0) {
  $tmp = New-Object byte[] ($fw.Length + 1)
  [Array]::Copy($fw, $tmp, $fw.Length)
  $tmp[$tmp.Length - 1] = 0xFF
  $fw = $tmp
}

function To-LeHex32([uint32]$v) {
  return ('{0:x2}{1:x2}{2:x2}{3:x2}' -f ($v -band 0xff), (($v -shr 8) -band 0xff), (($v -shr 16) -band 0xff), (($v -shr 24) -band 0xff))
}

function To-LeHex16([uint16]$v) {
  return ('{0:x2}{1:x2}' -f ($v -band 0xff), (($v -shr 8) -band 0xff))
}

function HexToBytes([string]$hex) {
  $bytes = New-Object byte[] ($hex.Length / 2)
  for ($i = 0; $i -lt $bytes.Length; $i++) {
    $bytes[$i] = [Convert]::ToByte($hex.Substring($i * 2, 2), 16)
  }
  return $bytes
}

$p = $null
$client = $null

try {
  $args = @('-p', '61234', '-d', '-k', '--halt', '--frequency', '100', '-cp', $cp, '-f', $log, '-l', '3')
  $p = Start-Process -FilePath $server -ArgumentList $args -PassThru -WindowStyle Hidden
  Start-Sleep -Seconds 3

  $client = [System.Net.Sockets.TcpClient]::new()
  $client.ReceiveTimeout = 10000
  $client.SendTimeout = 10000
  $client.Connect('127.0.0.1', 61234)
  $stream = $client.GetStream()

  function Read-ByteStrict {
    $b = $stream.ReadByte()
    if ($b -lt 0) { throw 'RSP connection closed' }
    return [byte]$b
  }

  function Send-Rsp([string]$payload) {
    $bytes = [System.Text.Encoding]::ASCII.GetBytes($payload)
    $sum = 0
    foreach ($b in $bytes) { $sum = ($sum + $b) -band 0xff }
    $packet = [System.Text.Encoding]::ASCII.GetBytes('$' + $payload + ('#{0:x2}' -f $sum))
    $stream.Write($packet, 0, $packet.Length)

    $ack = Read-ByteStrict
    while ($ack -ne [byte][char]'+') { $ack = Read-ByteStrict }

    do { $c = Read-ByteStrict } while ($c -ne [byte][char]'$')
    $respBytes = New-Object System.Collections.Generic.List[byte]
    while ($true) {
      $c = Read-ByteStrict
      if ($c -eq [byte][char]'#') { break }
      $respBytes.Add($c)
    }

    [void](Read-ByteStrict)
    [void](Read-ByteStrict)
    $plus = [byte[]]([byte][char]'+')
    $stream.Write($plus, 0, 1)
    return [System.Text.Encoding]::ASCII.GetString($respBytes.ToArray())
  }

  function Cmd([string]$payload) {
    $r = Send-Rsp $payload
    if ($r -like 'E*') { throw "RSP command failed: $payload -> $r" }
    return $r
  }

  function Write32([uint32]$addr, [uint32]$val) {
    [void](Cmd ('M{0:x},4:{1}' -f $addr, (To-LeHex32 $val)))
  }

  function Write16([uint32]$addr, [uint16]$val) {
    [void](Cmd ('M{0:x},2:{1}' -f $addr, (To-LeHex16 $val)))
  }

  function Read32([uint32]$addr) {
    $h = Cmd ('m{0:x},4' -f $addr)
    $b = HexToBytes $h
    return [BitConverter]::ToUInt32($b, 0)
  }

  function WaitFlash {
    for ($i = 0; $i -lt 200; $i++) {
      $sr = Read32 0x4002200c
      if (($sr -band 1) -eq 0) { return $sr }
      Start-Sleep -Milliseconds 2
    }
    throw 'flash busy timeout'
  }

  [void](Cmd '?')

  Write32 0x40022004 0x45670123
  Write32 0x40022004 ([uint32]::Parse('CDEF89AB', [Globalization.NumberStyles]::HexNumber))
  Write32 0x4002200c 0x00000034

  $pages = [Math]::Ceiling($fw.Length / 1024)
  for ($page = 0; $page -lt $pages; $page++) {
    $addr = [uint32](0x08000000 + ($page * 1024))
    Write32 0x40022010 0x00000002
    Write32 0x40022014 $addr
    Write32 0x40022010 0x00000042
    [void](WaitFlash)
    Write32 0x4002200c 0x00000034
  }

  Write32 0x40022010 0x00000001
  $count = 0
  for ($i = 0; $i -lt $fw.Length; $i += 2) {
    $val = [uint16]([uint16]$fw[$i] -bor ([uint16]$fw[$i + 1] -shl 8))
    Write16 ([uint32](0x08000000 + $i)) $val
    [void](WaitFlash)
    $count++
    if (($count % 128) -eq 0) {
      Write32 0x4002200c 0x00000034
      "WROTE_HALFWORDS=$count"
    }
  }

  Write32 0x4002200c 0x00000034
  Write32 0x40022010 0x00000080

  $read = New-Object byte[] $origLen
  $pos = 0
  while ($pos -lt $origLen) {
    $len = [Math]::Min(256, $origLen - $pos)
    $h = Cmd ('m{0:x},{1:x}' -f (0x08000000 + $pos), $len)
    $chunk = HexToBytes $h
    [Array]::Copy($chunk, 0, $read, $pos, $len)
    $pos += $len
  }

  $ok = $true
  for ($i = 0; $i -lt $origLen; $i++) {
    if ($read[$i] -ne $fw[$i]) {
      "VERIFY_MISMATCH offset=0x$($i.ToString('x')) expected=0x$($fw[$i].ToString('x2')) actual=0x$($read[$i].ToString('x2'))"
      $ok = $false
      break
    }
  }

  if (-not $ok) { throw 'verify failed' }

  [void](Cmd 'qRcmd,7265736574')
  'FLASH_OK'
  "BYTES=$origLen"
  "PAGES=$pages"
}
finally {
  if ($client) { $client.Close() }
  if ($p -and -not $p.HasExited) { Stop-Process -Id $p.Id -Force }
}
