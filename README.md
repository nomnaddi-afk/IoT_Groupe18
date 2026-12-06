# Système de présence RFID : Projet IoT (Groupe 18)

Projet de fin de module IoT, 3ème Licence SI, Faculté des Sciences Semlalia, Université Cadi Ayyad, A.U 2026/2027.

**Membres :**
- ELAGGUIDI Hafsa (cheffe de projet, serveur)
- DOUAGHRI Hiba (interface, outils, documentation)
- JAABARI Rida (simulation ESP32 / Wokwi)
- CHIGUER Ayoub (logique et base de données)

## Description

Système d'émargement automatique : l'étudiant présente son badge RFID, l'ESP32 vérifie la présence (capteur PIR) et envoie l'UID au serveur. Le serveur enregistre la présence (à l'heure, en retard, doublon, badge inconnu) et la restitue en temps réel sur un tableau de bord enseignant.

## Architecture à 4 couches

| Couche | Réalisation |
|---|---|
| 1. Perception | ESP32 (Wokwi), capteur PIR, lecture de badge RFID (UID saisi dans le Serial Monitor), 2 LEDs, buzzer |
| 2. Passerelle / réseau | ESP32 Wi-Fi, requêtes HTTP POST (JSON) vers l'API REST, tunnel HTTPS Cloudflare pour la simulation |
| 3. Traitement | `server.py` (Python 3), base SQLite, règles : retard après 15 min, détection de doublon, badge inconnu, clôture de séance, calcul d'assiduité et alertes |
| 4. Application | `index.html` : tableau de bord enseignant (temps réel, historique, statistiques, gestion des séances) |

## Contenu du dépôt

```
server.py                 Serveur HTTP + API REST + SQLite
index.html                Tableau de bord enseignant
esp32_wokwi/sketch.ino    Code ESP32 (Wokwi)
esp32_wokwi/diagram.json  Schéma de câblage Wokwi
demarrer.bat              Lancement rapide (Windows)
lancer_tunnel.ps1         Tunnel Cloudflare + mise à jour de l'URL
LISEZMOI.txt              Notes de démarrage
```

La base `projet_iot_bdd.db` est créée automatiquement au premier lancement.

## Lancement

**Prérequis :** Python 3 (aucune bibliothèque externe). Pour Wokwi : `cloudflared`.

1. Serveur : double-clic sur `demarrer.bat` (Windows) ou `python3 server.py` (Linux / macOS).
2. Ouvrir http://localhost:8080, se connecter (mot de passe par défaut : `groupe18`), cliquer sur **Démarrer séance**.
3. Sur wokwi.com, créer un projet ESP32 et coller `diagram.json` et `sketch.ino`.
4. Lancer la simulation, cliquer sur **Simulate motion** sur le PIR, puis saisir un UID dans le Serial Monitor :

| UID | Étudiant |
|---|---|
| `A3F2C1B4` | ELAGGUIDI Hafsa |
| `1B2C3D4E` | DOUAGHRI Hiba |
| `DEADBEEF` | JAABARI Rida |
| `CAFEBABE` | CHIGUER Ayoub |

## API ESP32

```
POST <adresse>/api/scan
Headers : Content-Type: application/json
          X-Device-Key: iot-groupe18
Body    : {"uid": "A3F2C1B4", "pir": true}
```

Réponses : `A_L_HEURE`, `EN_RETARD`, `DOUBLON`, `TOKEN_INCONNU`, `SEANCE_CLOTUREE`, `IGNORE`.

## Sécurité

- Authentification enseignant par mot de passe, session par token aléatoire, cookie `HttpOnly` + `SameSite=Strict`, expiration après 1 h.
- Authentification de l'appareil par clé `X-Device-Key`.
- Comparaison des secrets en temps constant (`hmac.compare_digest`).
- Journal de sécurité pour les badges inconnus.
- Transport HTTPS via le tunnel Cloudflare (simulation).
- Secrets modifiables par variables d'environnement : `ENSEIGNANT_PASS`, `DEVICE_KEY`. Les valeurs par défaut sont réservées à la démonstration.
