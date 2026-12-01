$ErrorActionPreference = "Stop"
$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
Set-Location $scriptDir

$uiExe = Join-Path $scriptDir "build\salad-monitor-ui.exe"
if (-not (Test-Path $uiExe)) {
    Write-Host "ERROR: $uiExe not found. Please build the project first." -ForegroundColor Red
    exit 1
}

$cf = Get-Command "cloudflared" -ErrorAction SilentlyContinue
if (-not $cf) {
    $defaultCf = "${env:ProgramFiles(x86)}\cloudflared\cloudflared.exe"
    $defaultCf64 = "${env:ProgramFiles}\cloudflared\cloudflared.exe"
    if (Test-Path $defaultCf64) { $cf = $defaultCf64 }
    elseif (Test-Path $defaultCf) { $cf = $defaultCf }
} else {
    $cf = $cf.Source
}

$cfProc = $null
$tunnelLog = Join-Path $scriptDir "cloudflared.log"
Remove-Item $tunnelLog -Force -ErrorAction SilentlyContinue

if ($cf) {
    Write-Host "Starting Cloudflare Tunnel for http://127.0.0.1:8080..." -ForegroundColor Cyan
    $cfProc = Start-Process -FilePath $cf `
        -ArgumentList "tunnel", "--no-autoupdate", "--url", "http://127.0.0.1:8080", "--logfile", $tunnelLog `
        -WindowStyle Hidden -PassThru

    $tunnelUrl = $null
    for ($i = 0; $i -lt 30; $i++) {
        Start-Sleep -Milliseconds 500
        if (Test-Path $tunnelLog) {
            $content = Get-Content $tunnelLog -Raw -ErrorAction SilentlyContinue
            if ($content -match "https://[a-zA-Z0-9\-]+\.trycloudflare\.com") {
                $tunnelUrl = $Matches[0]
                break
            }
        }
    }

    if ($tunnelUrl) {
        Set-Clipboard -Value $tunnelUrl
        Write-Host ""
        Write-Host "============================================================" -ForegroundColor Green
        Write-Host "  DASHBOARD_URL (copied to clipboard):" -ForegroundColor Green
        Write-Host "  $tunnelUrl" -ForegroundColor Yellow
        Write-Host "============================================================" -ForegroundColor Green
        Write-Host ""
    } else {
        Write-Host "Warning: Tunnel started, but URL not detected yet. Check cloudflared.log." -ForegroundColor Yellow
    }
} else {
    Write-Host "cloudflared not found; starting UI locally on port 8080 only." -ForegroundColor Yellow
}

Write-Host "Launching SaladCloud Pearl Miner Watchdog UI..." -ForegroundColor Cyan
$uiProc = Start-Process -FilePath $uiExe -PassThru
$uiProc.WaitForExit()

if ($cfProc -and -not $cfProc.HasExited) {
    Write-Host "Stopping Cloudflare Tunnel..." -ForegroundColor Cyan
    Stop-Process -Id $cfProc.Id -Force -ErrorAction SilentlyContinue
}
