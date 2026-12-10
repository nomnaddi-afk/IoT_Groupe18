# ==============================================================================
# lancer_tunnel.ps1 : Lance un tunnel Cloudflare HTTPS vers server.py (port 8080)
# et met a jour automatiquement l'URL dans esp32_wokwi\sketch.ino
# ==============================================================================

Set-Location $PSScriptRoot
$env:Path = [System.Environment]::GetEnvironmentVariable("Path", "Machine") + ";" + [System.Environment]::GetEnvironmentVariable("Path", "User")

$port = 8080
$deviceKey = "iot-groupe18"

Write-Host "==========================================================" -ForegroundColor Cyan
Write-Host "  DEMARRAGE DU TUNNEL WOKWI (PRESENCE RFID - GROUPE 18)   " -ForegroundColor Cyan
Write-Host "==========================================================" -ForegroundColor Cyan

# 1) Verifier que server.py repond (avec quelques essais)
$srvOk = $false
for ($i = 0; $i -lt 6 -and -not $srvOk; $i++) {
    try {
        Invoke-WebRequest "http://127.0.0.1:$port/api/health" -UseBasicParsing -TimeoutSec 3 | Out-Null
        $srvOk = $true
    }
    catch {
        Start-Sleep -Milliseconds 500
    }
}
if ($srvOk) {
    Write-Host "[OK] Serveur detecte sur http://127.0.0.1:$port" -ForegroundColor Green
}
else {
    Write-Host "[ERREUR] Le serveur ne repond pas sur le port $port." -ForegroundColor Red
    Write-Host "Lancez d'abord server.py (ou double-cliquez sur demarrer.bat)." -ForegroundColor Yellow
    exit 1
}

# 2) Verifier que cloudflared est installe
$cfCmd = Get-Command cloudflared -ErrorAction SilentlyContinue
if (-not $cfCmd) {
    Write-Host "[INFO] cloudflared n'est pas installe sur ce PC." -ForegroundColor Yellow
    Write-Host "Le dashboard local fonctionne sur http://localhost:$port." -ForegroundColor White
    Write-Host "Pour connecter Wokwi, installez cloudflared en 1 commande :" -ForegroundColor White
    Write-Host "  winget install Cloudflare.cloudflared" -ForegroundColor Cyan
    Write-Host "Puis relancez .\lancer_tunnel.ps1" -ForegroundColor White
    exit 0
}

# 3) (Re)lancer le tunnel en arriere-plan
Get-Process cloudflared -ErrorAction SilentlyContinue | Stop-Process -Force
$log = Join-Path $env:TEMP "cloudflared_iot.log"
Remove-Item $log -ErrorAction SilentlyContinue

Start-Process cloudflared -ArgumentList "tunnel", "--url", "http://127.0.0.1:$port" -RedirectStandardError $log -WindowStyle Hidden
Write-Host "Demarrage du tunnel Cloudflare..."

# 4) Recuperer l'URL publique dans le journal
$adresse = $null
for ($i = 0; $i -lt 40 -and -not $adresse; $i++) {
    Start-Sleep -Seconds 1
    if (Test-Path $log) {
        $txt = Get-Content $log -Raw -ErrorAction SilentlyContinue
        if ($txt) {
            $m = [regex]::Matches($txt, 'https://(?!api\.)[a-z0-9-]+\.trycloudflare\.com')
            if ($m.Count -gt 0) {
                $adresse = $m[0].Value
            }
        }
    }
}

if (-not $adresse) {
    Write-Host "[ERREUR] Impossible de recuperer l'adresse du tunnel (voir $log)" -ForegroundColor Red
    exit 1
}

# 5) Mettre a jour esp32_wokwi\sketch.ino
$sketchPath = Join-Path $PSScriptRoot "esp32_wokwi\sketch.ino"
if (Test-Path $sketchPath) {
    $contenu = [System.IO.File]::ReadAllText($sketchPath)
    $contenu = $contenu -replace 'https://[^"/]+/api/scan', "$adresse/api/scan"
    [System.IO.File]::WriteAllText($sketchPath, $contenu, (New-Object System.Text.UTF8Encoding($false)))
    Write-Host "[OK] esp32_wokwi\sketch.ino mis a jour avec la nouvelle URL." -ForegroundColor Green
}

# 6) Tester l'accessibilite du tunnel (pir=false -> aucune modification en base)
Write-Host "Verification du tunnel..."
$ok = $false
for ($i = 0; $i -lt 15 -and -not $ok; $i++) {
    try {
        Invoke-RestMethod -Method Post -Uri "$adresse/api/scan" -Headers @{"X-Device-Key" = $deviceKey} -ContentType "application/json" -Body '{"uid":"00000000","pir":false}' -TimeoutSec 6 | Out-Null
        $ok = $true
    }
    catch {
        Start-Sleep -Seconds 2
    }
}

Write-Host ""
if ($ok) {
    Write-Host "TUNNEL OK : $adresse" -ForegroundColor Green
} else {
    Write-Host "Tunnel demarre (en cours de propagation) : $adresse" -ForegroundColor Yellow
}

Set-Clipboard $adresse
Write-Host "URL copiee dans le presse-papiers." -ForegroundColor Cyan
Write-Host ""
Write-Host "ETAPES SUIVANTES :" -ForegroundColor Yellow
Write-Host "1. Ouvrez le dashboard : http://localhost:$port"
Write-Host "2. Connectez-vous et cliquez sur 'Demarrer seance'"
Write-Host "3. Dans Wokwi, collez esp32_wokwi\sketch.ino et esp32_wokwi\diagram.json"
Write-Host "4. Cliquez sur 'Simulate motion' sur le PIR puis saisissez un UID (ex: A3F2C1B4)"
Write-Host ""
Write-Host "Pour arreter le tunnel : Stop-Process -Name cloudflared" -ForegroundColor Gray
