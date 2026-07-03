param(
  [string]$Port = "COM5",
  [int]$Baud = 115200,
  [string]$CommandFile = ""
)

$ErrorActionPreference = "Stop"

$serial = New-Object System.IO.Ports.SerialPort $Port, $Baud, "None", 8, "One"
$serial.ReadTimeout = 500
$serial.NewLine = "`n"

try {
  $serial.Open()
  $serial.DiscardInBuffer()
  $lastCommandWrite = 0L

  while ($true) {
    if (($CommandFile.Length -gt 0) -and (Test-Path -LiteralPath $CommandFile)) {
      $item = Get-Item -LiteralPath $CommandFile
      if ($item.LastWriteTimeUtc.Ticks -ne $lastCommandWrite) {
        $lastCommandWrite = $item.LastWriteTimeUtc.Ticks
        $command = (Get-Content -LiteralPath $CommandFile -Raw).Trim()
        if ($command.Length -gt 0) {
          $serial.Write($command + "`n")
        }
      }
    }

    try {
      $line = $serial.ReadLine().Trim()
      if ($line.Length -gt 0) {
        Write-Output $line
        [Console]::Out.Flush()
      }
    }
    catch [System.TimeoutException] {
    }
  }
}
finally {
  if ($serial.IsOpen) {
    $serial.Close()
  }
}
