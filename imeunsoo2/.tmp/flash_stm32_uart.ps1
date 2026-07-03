param(
    [string]$Port = "COM5",
    [string]$Bin = "build\DebugAscii\imeunsoo2.bin",
    [int]$Baud = 115200,
    [uint32]$Address = 0x08000000,
    [int]$SyncRetrySeconds = 20
)

$ErrorActionPreference = "Stop"
$Ack = 0x79
$Nack = 0x1F

function Open-BootPort {
    param([string]$Port, [int]$Baud)

    $sp = [System.IO.Ports.SerialPort]::new(
        $Port,
        $Baud,
        [System.IO.Ports.Parity]::Even,
        8,
        [System.IO.Ports.StopBits]::One
    )
    $sp.ReadTimeout = 1200
    $sp.WriteTimeout = 1200
    $sp.DtrEnable = $false
    $sp.RtsEnable = $false
    $sp.Open()
    $sp.DiscardInBuffer()
    $sp.DiscardOutBuffer()
    return $sp
}

function Read-Byte {
    param($Serial, [int]$TimeoutMs = 1200)

    $oldTimeout = $Serial.ReadTimeout
    $Serial.ReadTimeout = $TimeoutMs
    try {
        return $Serial.ReadByte()
    } finally {
        $Serial.ReadTimeout = $oldTimeout
    }
}

function Wait-Ack {
    param($Serial, [string]$Step, [int]$TimeoutMs = 1200)

    $value = Read-Byte $Serial $TimeoutMs
    if ($value -eq $Ack) {
        return
    }
    if ($value -eq $Nack) {
        throw "${Step}: bootloader returned NACK"
    }
    throw ("{0}: expected ACK 0x79, got 0x{1:X2}" -f $Step, $value)
}

function Write-Bytes {
    param($Serial, [byte[]]$Bytes)

    $Serial.Write($Bytes, 0, $Bytes.Length)
}

function Send-Command {
    param($Serial, [byte]$Command, [string]$Name)

    Write-Bytes $Serial ([byte[]]@($Command, ($Command -bxor 0xFF)))
    Wait-Ack $Serial $Name
}

function Get-Xor {
    param([byte[]]$Bytes)

    [byte]$xor = 0
    foreach ($byte in $Bytes) {
        $xor = $xor -bxor $byte
    }
    return $xor
}

function Send-Address {
    param($Serial, [uint32]$Address, [string]$Step)

    [byte[]]$bytes = @(
        [byte](($Address -shr 24) -band 0xFF),
        [byte](($Address -shr 16) -band 0xFF),
        [byte](($Address -shr 8) -band 0xFF),
        [byte]($Address -band 0xFF)
    )
    Write-Bytes $Serial ($bytes + [byte[]]@(Get-Xor $bytes))
    Wait-Ack $Serial $Step
}

function Sync-Bootloader {
    param($Serial, [int]$RetrySeconds)

    $deadline = [DateTime]::UtcNow.AddSeconds($RetrySeconds)
    $lastError = $null
    do {
        try {
            $Serial.DiscardInBuffer()
            Write-Bytes $Serial ([byte[]]@(0x7F))
            Wait-Ack $Serial "sync" 700
            return
        } catch {
            $lastError = $_.Exception.Message
            Start-Sleep -Milliseconds 300
        }
    } while ([DateTime]::UtcNow -lt $deadline)

    throw "sync timeout after ${RetrySeconds}s: $lastError"
}

function Get-BootloaderId {
    param($Serial)

    Send-Command $Serial 0x02 "get-id command"
    $count = Read-Byte $Serial 1200
    [byte[]]$idBytes = @()
    for ($i = 0; $i -le $count; $i++) {
        $idBytes += [byte](Read-Byte $Serial 1200)
    }
    Wait-Ack $Serial "get-id data"
    return ($idBytes | ForEach-Object { "{0:X2}" -f $_ }) -join ""
}

function Erase-Flash {
    param($Serial)

    try {
        Send-Command $Serial 0x43 "erase command"
        Write-Bytes $Serial ([byte[]]@(0xFF, 0x00))
        Wait-Ack $Serial "global erase" 20000
        return "erase"
    } catch {
        Send-Command $Serial 0x44 "extended erase command"
        Write-Bytes $Serial ([byte[]]@(0xFF, 0xFF, 0x00))
        Wait-Ack $Serial "extended global erase" 30000
        return "extended erase"
    }
}

function Write-Chunk {
    param($Serial, [uint32]$Address, [byte[]]$Chunk)

    Send-Command $Serial 0x31 "write-memory command"
    Send-Address $Serial $Address "write address"

    [byte]$lengthByte = [byte]($Chunk.Length - 1)
    [byte[]]$payload = @($lengthByte) + $Chunk
    $checksum = Get-Xor $payload
    Write-Bytes $Serial ($payload + [byte[]]@($checksum))
    Wait-Ack $Serial ("write data at 0x{0:X8}" -f $Address) 3000
}

if (!(Test-Path -LiteralPath $Bin)) {
    throw "Binary not found: $Bin"
}

[byte[]]$image = [System.IO.File]::ReadAllBytes((Resolve-Path -LiteralPath $Bin))
if ($image.Length -eq 0) {
    throw "Binary is empty: $Bin"
}

$serial = $null
try {
    $serial = Open-BootPort $Port $Baud
    Sync-Bootloader $serial $SyncRetrySeconds
    $chipId = Get-BootloaderId $serial
    Write-Host ("Bootloader ACK, chip id: 0x{0}" -f $chipId)

    $eraseKind = Erase-Flash $serial
    Write-Host ("Flash erased using {0}" -f $eraseKind)

    $offset = 0
    while ($offset -lt $image.Length) {
        $remaining = $image.Length - $offset
        $chunkSize = [Math]::Min(256, $remaining)
        [byte[]]$chunk = New-Object byte[] $chunkSize
        [Array]::Copy($image, $offset, $chunk, 0, $chunkSize)

        $pad = (4 - ($chunk.Length % 4)) % 4
        if ($pad -ne 0) {
            $padded = New-Object byte[] ($chunk.Length + $pad)
            [Array]::Copy($chunk, 0, $padded, 0, $chunk.Length)
            for ($i = $chunk.Length; $i -lt $padded.Length; $i++) {
                $padded[$i] = 0xFF
            }
            $chunk = $padded
        }

        Write-Chunk $serial ($Address + $offset) $chunk
        $offset += $chunkSize
        Write-Host ("Wrote {0}/{1} bytes" -f $offset, $image.Length)
    }

    Write-Host ("Flash complete: {0} bytes to 0x{1:X8}" -f $image.Length, $Address)
} finally {
    if ($serial -ne $null) {
        if ($serial.IsOpen) {
            $serial.Close()
        }
        $serial.Dispose()
    }
}
