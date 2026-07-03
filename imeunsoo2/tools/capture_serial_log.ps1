param(
  [string]$Port = "COM5",
  [int]$Baud = 9600,
  [double]$DurationSeconds = 20,
  [string]$Output = "outputs\potentiometer_capture.log"
)

$ErrorActionPreference = "Stop"

$outDir = Split-Path -Parent $Output
if ($outDir) {
  New-Item -ItemType Directory -Force -Path $outDir | Out-Null
}

$serial = New-Object System.IO.Ports.SerialPort $Port, $Baud, "None", 8, "One"
$serial.ReadTimeout = 500
$serial.NewLine = "`n"

$lines = New-Object System.Collections.Generic.List[string]
$deadline = (Get-Date).AddSeconds($DurationSeconds)

try {
  $serial.Open()
  $serial.DiscardInBuffer()
  Write-Host "Capturing $DurationSeconds seconds from $Port at $Baud baud..."

  while ((Get-Date) -lt $deadline) {
    try {
      $line = $serial.ReadLine().Trim()
      if ($line.Length -gt 0) {
        $lines.Add($line)
        Write-Host $line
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

Set-Content -Path $Output -Value $lines -Encoding UTF8
Write-Host "Saved $($lines.Count) lines to $Output"
