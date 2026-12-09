# flash.ps1  (replacement for the old one in the CompressorProtect repo root)
# Flashes firmware_d to the CH32V003 with the repo's own minichlink.exe.
#
# Build first:   cd firmware_d ; pio run
# Then flash:    powershell -ExecutionPolicy Bypass -File .\flash.ps1
#
# Optional:      -Programmer esp32s2chfun   (or linke); empty = auto-detect
#                -Yes                        skip the confirmation question

param(
    [string]$Programmer = "",
    [switch]$Yes
)

$Minichlink = Join-Path $PSScriptRoot "ch32fun-master\minichlink\minichlink.exe"
$Bin        = Join-Path $PSScriptRoot "firmware_d\.pio\build\ch32v003a4m6\firmware.bin"
$MaxBytes   = 16256   # program limit from ldscript_nvm.ld (settings pages sit above it)

if (-not (Test-Path $Minichlink)) {
    Write-Host "ERROR: minichlink.exe not found at $Minichlink" -ForegroundColor Red
    exit 1
}
if (-not (Test-Path $Bin)) {
    Write-Host "ERROR: firmware.bin not found. Build it first:" -ForegroundColor Red
    Write-Host "  cd firmware_d ; pio run" -ForegroundColor Yellow
    exit 1
}

$size = (Get-Item $Bin).Length
Write-Host "Binary : $Bin" -ForegroundColor Cyan
Write-Host "Size   : $size bytes (limit $MaxBytes)" -ForegroundColor Cyan
if ($size -gt $MaxBytes) {
    Write-Host "ERROR: binary is larger than the program area, not flashing." -ForegroundColor Red
    exit 1
}

if (-not $Yes) {
    Write-Host ""
    Write-Host "Only flash with the board on a LOW-VOLTAGE bench supply, never on mains." -ForegroundColor Yellow
    $answer = Read-Host "Programmer wired (SWIO/GND/3V3) and board safe? Type YES to flash"
    if ($answer -ne "YES") { Write-Host "Cancelled."; exit 0 }
}

$mcArgs = @()
if ($Programmer) { $mcArgs += @("-C", $Programmer) }
$mcArgs += @("-w", $Bin, "0x08000000", "-b")

& $Minichlink @mcArgs 2>&1 | Write-Host

if ($LASTEXITCODE -eq 0) {
    Write-Host "`nSUCCESS: firmware flashed and rebooting." -ForegroundColor Green
} else {
    Write-Host "`nFLASH FAILED. Check SWIO / GND / 3V3 wiring and the programmer." -ForegroundColor Red
    exit 1
}
