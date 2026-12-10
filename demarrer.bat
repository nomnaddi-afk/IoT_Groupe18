@echo off
cd /d "%~dp0"

if not exist "server.py" goto NO_SERVER

set "PY="
python --version 2>nul | findstr /b "Python 3." >nul && set "PY=python"
if not defined PY py -3 --version 2>nul | findstr /b "Python 3." >nul && set "PY=py"
if not defined PY (
    for /d %%D in ("%LocalAppData%\Programs\Python\Python3*" "C:\Python3*" "C:\Program Files\Python3*") do if exist "%%~D\python.exe" set "PY=%%~D\python.exe"
)
if not defined PY goto NO_PYTHON
goto ASK_PASS

:NO_SERVER
echo [ERREUR] server.py introuvable dans ce dossier.
echo Si vous avez recu un fichier .zip, extrayez tout le dossier avant de lancer demarrer.bat.
pause
exit /b 1

:NO_PYTHON
echo [ERREUR] Python 3 est introuvable sur ce PC.
echo Installez Python 3 depuis https://www.python.org/downloads/
echo Cochez "Add python.exe to PATH" lors de l'installation.
pause
exit /b 1

:ASK_PASS
set "ENSEIGNANT_PASS="
set /p ENSEIGNANT_PASS=Mot de passe du tableau de bord - Entree pour groupe18 : 
if "%ENSEIGNANT_PASS%"=="" set "ENSEIGNANT_PASS=groupe18"

if "%PY%"=="py" (
    start "Serveur IoT - Groupe 18" cmd /k py -3 -u server.py
) else (
    start "Serveur IoT - Groupe 18" cmd /k ""%PY%" -u server.py"
)

echo Demarrage du serveur en cours...
powershell -NoProfile -ExecutionPolicy Bypass -Command "for($i=0;$i -lt 15;$i++){try{Invoke-WebRequest 'http://127.0.0.1:8080/api/health' -UseBasicParsing -TimeoutSec 2 | Out-Null; exit 0}catch{Start-Sleep -Milliseconds 500}}; exit 1"
if errorlevel 1 goto SERVER_FAIL

start "" http://localhost:8080
powershell -ExecutionPolicy Bypass -File "%~dp0lancer_tunnel.ps1"
pause
exit /b 0

:SERVER_FAIL
echo [ERREUR] Le serveur ne repond pas sur le port 8080.
echo Verifiez la fenetre "Serveur IoT - Groupe 18". Le port 8080 est peut-etre deja utilise.
pause
exit /b 1
