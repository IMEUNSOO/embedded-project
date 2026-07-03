$ErrorActionPreference = 'Stop'

# One-command build + flash for this STM32 Nucleo-F103RB project.
#
# This repository currently has a CMake/Ninja layout, not a CubeIDE
# .project/.cproject managed-build layout. The script therefore defaults to
# CMake build automation. If you later convert/import it as a CubeIDE managed
# project, set $UseCubeIdeHeadlessBuild = $true below.
#
# Non-ASCII Windows usernames can break GCC/objcopy/collect2 temporary paths.
# To avoid that, this script copies the project to an ASCII-only staging path
# and builds there:
#   current source -> C:\stm32cube_ascii\projects\imeunsoo2
#   build output   -> C:\stm32cube_ascii\build\imeunsoo2\Debug
#
# If you prefer a junction instead of copying, run from an elevated cmd:
#   mklink /J C:\stm32cube_ascii\projects\imeunsoo2 <original-project-path>
# Copying is the default because it keeps both source and build paths ASCII
# from the tools' point of view.

# -------------------------- User-editable variables --------------------------
$ProjectName = 'imeunsoo2'
$Configuration = 'Debug'
$GamePort = 'COM5'
$GameBaud = 115200

$SourceRoot = $PSScriptRoot
$AsciiRoot = 'C:\stm32cube_ascii'
$AsciiProjectRoot = Join-Path $AsciiRoot "projects\$ProjectName"
$AsciiBuildRoot = Join-Path $AsciiRoot "build\$ProjectName\$Configuration"
$AsciiWorkspaceRoot = Join-Path $AsciiRoot 'workspace'
$TempRoot = 'C:\Windows\Temp'

# Actual paths found in this environment.
$CMakeExe = Join-Path $env:LOCALAPPDATA 'stm32cube\bundles\cmake\4.3.1+st.1\bin\cmake.exe'
$NinjaExe = Join-Path $env:LOCALAPPDATA 'stm32cube\bundles\ninja\1.13.2+st.1\bin\ninja.exe'
$GnuToolchainBin = 'C:\stm32cube_ascii\gnu-tools-for-stm32\bin'
$ProgrammerCli = Join-Path $env:LOCALAPPDATA 'stm32cube\bundles\programmer\2.22.0+st.1\bin\STM32_Programmer_CLI.exe'
$StLinkGdbServer = Join-Path $env:LOCALAPPDATA 'stm32cube\bundles\stlink-gdbserver\7.13.0+st.3\bin\ST-LINK_gdbserver.exe'

# CubeIDE managed-builder headless mode. Keep false for this CMake project.
$UseCubeIdeHeadlessBuild = $false
$CubeIdeCli = ''
$CubeIdeSearchRoots = @(
  'C:\ST',
  'C:\Program Files\STMicroelectronics',
  'C:\Program Files (x86)\STMicroelectronics'
)

# STM32CubeProgrammer is attempted first. On this board/session, the Programmer
# CLI may fail to identify the target while ST-LINK GDB access still works, so
# the proven RSP fallback is enabled by default.
$UseRspFallbackIfProgrammerFails = $true

# Set this to $false if you want incremental builds in the ASCII build folder.
$CleanAsciiBuildBeforeConfigure = $true

# ------------------------------- Helpers ------------------------------------
function Write-Step([string]$Message) {
  Write-Host ''
  Write-Host "==> $Message" -ForegroundColor Cyan
}

function Assert-File([string]$Path, [string]$Name) {
  if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) {
    throw "$Name not found: $Path"
  }
}

function Assert-Directory([string]$Path, [string]$Name) {
  if (-not (Test-Path -LiteralPath $Path -PathType Container)) {
    throw "$Name not found: $Path"
  }
}

function Assert-UnderAsciiRoot([string]$Path) {
  $full = [System.IO.Path]::GetFullPath($Path)
  $root = [System.IO.Path]::GetFullPath($AsciiRoot)
  if (-not $full.StartsWith($root, [System.StringComparison]::OrdinalIgnoreCase)) {
    throw "Refusing to modify path outside ASCII root: $full"
  }
}

function Find-CubeIdeCli {
  if ($CubeIdeCli -and (Test-Path -LiteralPath $CubeIdeCli -PathType Leaf)) {
    return $CubeIdeCli
  }

  foreach ($root in $CubeIdeSearchRoots) {
    if (Test-Path -LiteralPath $root -PathType Container) {
      $found = Get-ChildItem -Path $root -Recurse -Filter stm32cubeidec.exe -ErrorAction SilentlyContinue |
        Select-Object -First 1
      if ($found) {
        return $found.FullName
      }
    }
  }

  return $null
}

function Invoke-RobocopyMirror([string]$From, [string]$To) {
  Assert-UnderAsciiRoot $To
  New-Item -ItemType Directory -Force -Path $To | Out-Null

  $args = @(
    $From,
    $To,
    '/MIR',
    '/XD', '.git', 'build', '.tmp', '.vscode', '.settings',
    '/XF', '*.log',
    '/NFL', '/NDL', '/NJH', '/NJS', '/NP'
  )

  & robocopy @args
  $rc = $LASTEXITCODE
  if ($rc -gt 7) {
    throw "robocopy failed with exit code $rc"
  }
}

function Invoke-CMakeBuild {
  Assert-File $CMakeExe 'CMake'
  Assert-File $NinjaExe 'Ninja'
  Assert-Directory $GnuToolchainBin 'ASCII GNU toolchain bin'
  Assert-File (Join-Path $GnuToolchainBin 'arm-none-eabi-gcc.exe') 'arm-none-eabi-gcc'

  if ($CleanAsciiBuildBeforeConfigure -and (Test-Path -LiteralPath $AsciiBuildRoot)) {
    Assert-UnderAsciiRoot $AsciiBuildRoot
    Remove-Item -LiteralPath $AsciiBuildRoot -Recurse -Force
  }

  New-Item -ItemType Directory -Force -Path $AsciiBuildRoot | Out-Null

  $env:TEMP = $TempRoot
  $env:TMP = $TempRoot
  $env:PATH = "$GnuToolchainBin;$(Split-Path -Parent $NinjaExe);$env:PATH"

  $toolchainFile = Join-Path $AsciiProjectRoot 'cmake\gnu-tools-for-stm32.cmake'
  Assert-File $toolchainFile 'CMake toolchain file'

  $configureArgs = @(
    '-S', $AsciiProjectRoot,
    '-B', $AsciiBuildRoot,
    '-G', 'Ninja',
    "-DCMAKE_MAKE_PROGRAM=$NinjaExe",
    "-DCMAKE_TOOLCHAIN_FILE=$toolchainFile",
    "-DCMAKE_BUILD_TYPE=$Configuration",
    '-DCMAKE_EXPORT_COMPILE_COMMANDS=ON',
    '-DCMSIS_Dcore=Cortex-M3',
    '-DCMSIS_Dendian=Little-endian'
  )

  Write-Step 'Configuring CMake project in ASCII path'
  & $CMakeExe @configureArgs
  if ($LASTEXITCODE -ne 0) {
    throw "CMake configure failed with exit code $LASTEXITCODE"
  }

  Write-Step 'Building firmware'
  & $CMakeExe --build $AsciiBuildRoot --config $Configuration
  if ($LASTEXITCODE -ne 0) {
    throw "CMake build failed with exit code $LASTEXITCODE"
  }
}

function Invoke-CubeIdeHeadlessBuild {
  $cubeIde = Find-CubeIdeCli
  if (-not $cubeIde) {
    throw 'stm32cubeidec.exe was not found. Set $CubeIdeCli at the top of this script.'
  }

  if (-not (Test-Path -LiteralPath (Join-Path $AsciiProjectRoot '.project'))) {
    throw 'CubeIDE headless managed build needs .project/.cproject. This project is currently CMake-based.'
  }

  New-Item -ItemType Directory -Force -Path $AsciiWorkspaceRoot | Out-Null

  Write-Step 'Running STM32CubeIDE headless cleanBuild'
  & $cubeIde `
    --launcher.suppressErrors `
    -nosplash `
    -application org.eclipse.cdt.managedbuilder.core.headlessbuild `
    -data $AsciiWorkspaceRoot `
    -cleanBuild $ProjectName

  if ($LASTEXITCODE -ne 0) {
    throw "STM32CubeIDE headless build failed with exit code $LASTEXITCODE"
  }
}

function Get-FirmwareBin {
  $bin = Join-Path $AsciiBuildRoot "$ProjectName.bin"
  if (Test-Path -LiteralPath $bin -PathType Leaf) {
    return $bin
  }

  $found = Get-ChildItem -Path $AsciiBuildRoot -Recurse -Filter '*.bin' -ErrorAction SilentlyContinue |
    Sort-Object LastWriteTime -Descending |
    Select-Object -First 1

  if (-not $found) {
    throw "No .bin firmware found under $AsciiBuildRoot"
  }

  return $found.FullName
}

function Invoke-ProgrammerFlash([string]$BinPath) {
  Assert-File $ProgrammerCli 'STM32_Programmer_CLI.exe'

  Write-Step 'Flashing with STM32CubeProgrammer CLI'
  $programmerOutput = & $ProgrammerCli -c port=SWD freq=100 mode=UR reset=HWrst -w $BinPath 0x08000000 -v -rst 2>&1
  $programmerExitCode = $LASTEXITCODE
  foreach ($line in $programmerOutput) {
    Write-Host $line
  }
  return [int]$programmerExitCode
}

function Clear-GamePort([string]$PortName, [int]$Baud) {
  Write-Step "Freeing $PortName for the game/UART link"

  # Leftover bridge/game processes from a previous run hold the COM port open
  # even after their parent python.exe is killed, since Start-Process does not
  # kill the child powershell.exe it spawned. Stop those first.
  Get-CimInstance Win32_Process -ErrorAction SilentlyContinue | Where-Object {
    ($_.CommandLine -match 'serial_pot_stream\.ps1') -or ($_.CommandLine -match 'pot_flying_game\.py')
  } | ForEach-Object {
    Write-Host "  stopping leftover process (PID $($_.ProcessId)): $($_.Name)"
    try { Stop-Process -Id $_.ProcessId -Force -ErrorAction Stop } catch {}
  }

  # STM32Cube VS Code extension's stlinkserver can hold the ST-LINK virtual COM
  # port open for debugging, which denies the game exclusive access to it.
  # Flashing is already complete by the time this runs, so stopping it is safe.
  Get-Process -Name 'stlinkserver' -ErrorAction SilentlyContinue | ForEach-Object {
    Write-Host "  stopping stlinkserver (PID $($_.Id)) to release $PortName"
    try { Stop-Process -Id $_.Id -Force -ErrorAction Stop } catch {}
  }

  Start-Sleep -Seconds 1

  try {
    $probe = New-Object System.IO.Ports.SerialPort $PortName, $Baud, 'None', 8, 'One'
    $probe.Open()
    $probe.Close()
    Write-Host "  $PortName is free." -ForegroundColor Green
  }
  catch {
    Write-Host "  Warning: $PortName still appears busy: $($_.Exception.Message)" -ForegroundColor Yellow
  }
}

function Convert-LeHex32([uint32]$v) {
  return ('{0:x2}{1:x2}{2:x2}{3:x2}' -f ($v -band 0xff), (($v -shr 8) -band 0xff), (($v -shr 16) -band 0xff), (($v -shr 24) -band 0xff))
}

function Convert-LeHex16([uint16]$v) {
  return ('{0:x2}{1:x2}' -f ($v -band 0xff), (($v -shr 8) -band 0xff))
}

function Convert-HexToBytes([string]$hex) {
  $bytes = New-Object byte[] ($hex.Length / 2)
  for ($i = 0; $i -lt $bytes.Length; $i++) {
    $bytes[$i] = [Convert]::ToByte($hex.Substring($i * 2, 2), 16)
  }
  return $bytes
}

function Invoke-RspFlashFallback([string]$BinPath) {
  Assert-File $StLinkGdbServer 'ST-LINK_gdbserver.exe'
  Assert-File $BinPath 'Firmware .bin'

  Write-Step 'Falling back to direct ST-LINK RSP flash'
  $programmerBin = Split-Path -Parent $ProgrammerCli
  $log = Join-Path $AsciiRoot 'stlink_rsp_flash.log'
  Remove-Item -LiteralPath $log -ErrorAction SilentlyContinue

  $fw = [System.IO.File]::ReadAllBytes($BinPath)
  $origLen = $fw.Length
  if (($fw.Length % 2) -ne 0) {
    $tmp = New-Object byte[] ($fw.Length + 1)
    [Array]::Copy($fw, $tmp, $fw.Length)
    $tmp[$tmp.Length - 1] = 0xFF
    $fw = $tmp
  }

  $p = $null
  $client = $null
  $stream = $null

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

  function Send-RspNoReply([string]$payload) {
    $bytes = [System.Text.Encoding]::ASCII.GetBytes($payload)
    $sum = 0
    foreach ($b in $bytes) { $sum = ($sum + $b) -band 0xff }
    $packet = [System.Text.Encoding]::ASCII.GetBytes('$' + $payload + ('#{0:x2}' -f $sum))
    $stream.Write($packet, 0, $packet.Length)

    $ack = Read-ByteStrict
    while ($ack -ne [byte][char]'+') { $ack = Read-ByteStrict }
  }

  function Cmd([string]$payload) {
    $r = Send-Rsp $payload
    if ($r -cmatch '^E[0-9A-Fa-f]{2}$') { throw "RSP command failed: $payload -> $r" }
    return $r
  }

  function Write32([uint32]$addr, [uint32]$val) {
    [void](Cmd ('M{0:x},4:{1}' -f $addr, (Convert-LeHex32 $val)))
  }

  function Write16([uint32]$addr, [uint16]$val) {
    [void](Cmd ('M{0:x},2:{1}' -f $addr, (Convert-LeHex16 $val)))
  }

  function Read32([uint32]$addr) {
    $h = Cmd ('m{0:x},4' -f $addr)
    $b = Convert-HexToBytes $h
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

  try {
    $serverArgs = @('-p', '61234', '-d', '-k', '--halt', '--frequency', '100', '-cp', $programmerBin, '-f', $log, '-l', '3')
    $p = Start-Process -FilePath $StLinkGdbServer -ArgumentList $serverArgs -PassThru -WindowStyle Hidden
    Start-Sleep -Seconds 3

    $client = [System.Net.Sockets.TcpClient]::new()
    $client.ReceiveTimeout = 10000
    $client.SendTimeout = 10000
    $client.Connect('127.0.0.1', 61234)
    $stream = $client.GetStream()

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
      if (($count % 256) -eq 0) {
        Write32 0x4002200c 0x00000034
        Write-Host "    wrote $count halfwords"
      }
    }

    Write32 0x4002200c 0x00000034
    Write32 0x40022010 0x00000080

    $read = New-Object byte[] $origLen
    $pos = 0
    while ($pos -lt $origLen) {
      $len = [Math]::Min(256, $origLen - $pos)
      $h = Cmd ('m{0:x},{1:x}' -f (0x08000000 + $pos), $len)
      $chunk = Convert-HexToBytes $h
      [Array]::Copy($chunk, 0, $read, $pos, $len)
      $pos += $len
    }

    for ($i = 0; $i -lt $origLen; $i++) {
      if ($read[$i] -ne $fw[$i]) {
        throw "verify mismatch at 0x$($i.ToString('x')): expected 0x$($fw[$i].ToString('x2')), actual 0x$($read[$i].ToString('x2'))"
      }
    }

    [void](Cmd 'qRcmd,7265736574')
    Send-RspNoReply 'c'
    Start-Sleep -Milliseconds 200
    Write-Host "FLASH_OK via RSP fallback ($origLen bytes, $pages pages)" -ForegroundColor Green
  }
  finally {
    if ($client) { $client.Close() }
    if ($p -and -not $p.HasExited) { Stop-Process -Id $p.Id -Force }
  }
}

# --------------------------------- Main --------------------------------------
Write-Step 'Checking configured paths'
Assert-Directory $SourceRoot 'SourceRoot'
New-Item -ItemType Directory -Force -Path $AsciiRoot | Out-Null
Assert-UnderAsciiRoot $AsciiProjectRoot
Assert-UnderAsciiRoot $AsciiBuildRoot

Write-Host "Project:       $ProjectName"
Write-Host "SourceRoot:    $SourceRoot"
Write-Host "ASCII project: $AsciiProjectRoot"
Write-Host "ASCII build:   $AsciiBuildRoot"
Write-Host "GNU bin:       $GnuToolchainBin"
Write-Host "Programmer:    $ProgrammerCli"

Write-Step 'Copying source to ASCII-only project path'
Invoke-RobocopyMirror $SourceRoot $AsciiProjectRoot

if ($UseCubeIdeHeadlessBuild) {
  Invoke-CubeIdeHeadlessBuild
}
else {
  Invoke-CMakeBuild
}

$firmwareBin = Get-FirmwareBin
Write-Host "Firmware: $firmwareBin"

$flashExit = Invoke-ProgrammerFlash $firmwareBin
if ($flashExit -ne 0) {
  if (-not $UseRspFallbackIfProgrammerFails) {
    throw "STM32CubeProgrammer flash failed with exit code $flashExit"
  }

  Write-Host "STM32CubeProgrammer failed with exit code $flashExit; using fallback." -ForegroundColor Yellow
  Invoke-RspFlashFallback $firmwareBin
}
else {
  Write-Host 'FLASH_OK via STM32CubeProgrammer' -ForegroundColor Green
}

$gameScript = Join-Path $SourceRoot 'tools\pot_flying_game.py'
if (Test-Path -LiteralPath $gameScript -PathType Leaf) {
  Clear-GamePort $GamePort $GameBaud

  Write-Step 'Launching flying game'
  $oldTclLibrary = $env:TCL_LIBRARY
  $oldTkLibrary = $env:TK_LIBRARY
  $env:TCL_LIBRARY = 'C:\stm32cube_ascii\python_tcl\tcl8.6'
  $env:TK_LIBRARY = 'C:\stm32cube_ascii\python_tcl\tk8.6'
  Start-Process -FilePath 'python' -ArgumentList @(
    "`"$gameScript`"", '--port', $GamePort, '--baud', $GameBaud, '--start-open', '--invert-light'
  ) -WorkingDirectory $SourceRoot
  $env:TCL_LIBRARY = $oldTclLibrary
  $env:TK_LIBRARY = $oldTkLibrary
}
else {
  Write-Host "Game script not found, skipping launch: $gameScript" -ForegroundColor Yellow
}

Write-Step 'Done'
