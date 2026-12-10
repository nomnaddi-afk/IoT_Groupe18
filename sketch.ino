// ==============================================================================
// Simulation Wokwi : ESP32 + PIR HC-SR501 + LED Verte + LED Rouge + Buzzer
// Projet IoT S5 - Groupe 18 (Faculte des Sciences Semlalia - Marrakech)
// Compatible avec server.py
// ==============================================================================
// Utilisation dans Wokwi :
// 1. Cliquez sur "Simulate motion" sur le capteur PIR.
// 2. Saisissez un UID dans le Serial Monitor (ex: A3F2C1B4) puis Entree.
// ==============================================================================

#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>

// ---------- Configuration reseau & API ----------
// Cette URL est mise a jour automatiquement par lancer_tunnel.ps1
const char* URL        = "https://friend-approve-numbers-zoo.trycloudflare.com/api/scan";
const char* DEVICE_KEY = "iot-groupe18"; // Doit correspondre a DEVICE_KEY dans server.py

// ---------- Broches ESP32 (voir diagram.json) ----------
const int PIN_PIR    = 13; // Capteur de mouvement PIR HC-SR501
const int PIN_LED_V  = 26; // LED Verte (Presence validee)
const int PIN_LED_R  = 27; // LED Rouge (Refus / Alerte)
const int PIN_BUZZER = 25; // Buzzer

unsigned long dernierMouvement = 0; // Fenetre active de 8 secondes apres detection PIR

void beep(int nbBips, int dureeMs = 120, int pauseMs = 100) {
  for (int i = 0; i < nbBips; i++) {
    tone(PIN_BUZZER, 1000);
    delay(dureeMs);
    noTone(PIN_BUZZER);
    if (i < nbBips - 1) {
      delay(pauseMs);
    }
  }
}

void flashLed(int pin, int dureeMs) {
  digitalWrite(pin, HIGH);
  delay(dureeMs);
  digitalWrite(pin, LOW);
}

void verifierWiFi() {
  if (WiFi.status() == WL_CONNECTED) {
    return;
  }
  Serial.print("[WIFI] Reconnexion");
  WiFi.disconnect();
  WiFi.begin("Wokwi-GUEST", "", 6);
  int essais = 0;
  while (WiFi.status() != WL_CONNECTED && essais < 25) {
    delay(200);
    Serial.print(".");
    essais++;
  }
  Serial.println(WiFi.status() == WL_CONNECTED ? " [OK]" : " [ECHEC]");
}

void setup() {
  Serial.begin(115200);
  delay(300);

  pinMode(PIN_PIR, INPUT);
  pinMode(PIN_LED_V, OUTPUT);
  pinMode(PIN_LED_R, OUTPUT);
  pinMode(PIN_BUZZER, OUTPUT);

  digitalWrite(PIN_LED_V, LOW);
  digitalWrite(PIN_LED_R, LOW);
  noTone(PIN_BUZZER);

  Serial.println("\n==================================================");
  Serial.println("  SYSTEME DE PRESENCE RFID - ESP32 WOKWI (GRP 18) ");
  Serial.println("==================================================");
  Serial.print("Connexion au WiFi Wokwi-GUEST");

  WiFi.begin("Wokwi-GUEST", "", 6);
  while (WiFi.status() != WL_CONNECTED) {
    delay(250);
    Serial.print(".");
  }

  Serial.println("\n[OK] WiFi connecte !");
  Serial.println("Etapes pour badger :");
  Serial.println(" 1. Cliquez sur le capteur PIR -> 'Simulate motion'.");
  Serial.println(" 2. Tapez un UID dans le Serial Monitor :");
  Serial.println("    - A3F2C1B4 : ELAGGUIDI Hafsa");
  Serial.println("    - 1B2C3D4E : DOUAGHRI Hiba");
  Serial.println("    - DEADBEEF : JAABARI Rida");
  Serial.println("    - CAFEBABE : CHIGUER Ayoub");
  Serial.println("==================================================\n");

  beep(1, 80);
}

void loop() {
  if (digitalRead(PIN_PIR) == HIGH) {
    if (dernierMouvement == 0 || (millis() - dernierMouvement > 4000)) {
      Serial.println("[PIR] Mouvement detecte ! Pret pour le scan du badge...");
    }
    dernierMouvement = millis();
  }

  if (!Serial.available()) {
    delay(40);
    return;
  }

  String uid = Serial.readStringUntil('\n');
  uid.replace("\r", "");
  uid.trim();
  uid.toUpperCase();
  if (uid.length() == 0) {
    return;
  }

  bool pirActif = (dernierMouvement != 0) && (millis() - dernierMouvement < 8000);

  Serial.println("\n--------------------------------------------------");
  Serial.print("[SCAN] UID : ");
  Serial.print(uid);
  Serial.print(" | PIR actif : ");
  Serial.println(pirActif ? "OUI" : "NON");

  if (!pirActif) {
    Serial.println("[INFO] Aucun mouvement PIR recent -> le serveur va ignorer ce scan.");
  }

  verifierWiFi();

  String jsonBody = "{\"uid\":\"" + uid + "\",\"pir\":" + (pirActif ? "true" : "false") + "}";

  WiFiClientSecure client;
  client.setInsecure(); // Pour la simulation Wokwi avec trycloudflare
  client.setHandshakeTimeout(15);
  HTTPClient http;
  http.setConnectTimeout(15000);
  http.setTimeout(15000);
  http.setReuse(false);

  int httpCode = -1;
  String response = "";

  for (int essai = 1; essai <= 2; essai++) {
    if (!http.begin(client, URL)) {
      Serial.println("[ERREUR] URL invalide : " + String(URL));
      flashLed(PIN_LED_R, 600);
      beep(3, 100, 80);
      return;
    }

    http.addHeader("Content-Type", "application/json");
    http.addHeader("X-Device-Key", DEVICE_KEY);

    httpCode = http.POST(jsonBody);
    response = (httpCode > 0) ? http.getString() : "";
    http.end();
    client.stop();

    if (httpCode > 0) {
      break;
    }
    if (essai == 1) {
      delay(400);
      verifierWiFi();
    }
  }

  Serial.println("[HTTP] Code retour : " + String(httpCode));
  if (httpCode <= 0) {
    Serial.println("[DETAIL] " + HTTPClient::errorToString(httpCode));
    Serial.println("[URL] " + String(URL));
  } else {
    Serial.println("[SERVEUR] " + response);
  }

  if (httpCode <= 0) {
    Serial.println("[ERREUR] Serveur inaccessible. Verifiez que lancer_tunnel.ps1 est actif.");
    flashLed(PIN_LED_R, 800);
    beep(3, 150, 100);
  } else if (response.indexOf("A_L_HEURE") >= 0) {
    Serial.println("[STATUS] -> A L'HEURE (Presence validee)");
    digitalWrite(PIN_LED_V, HIGH);
    beep(1, 200);
    delay(600);
    digitalWrite(PIN_LED_V, LOW);
  } else if (response.indexOf("EN_RETARD") >= 0) {
    Serial.println("[STATUS] -> EN RETARD (Presence validee avec retard)");
    flashLed(PIN_LED_V, 1200);
  } else if (response.indexOf("DOUBLON") >= 0) {
    Serial.println("[STATUS] -> DOUBLON (Badge deja scanne)");
    digitalWrite(PIN_LED_R, HIGH);
    beep(2, 120, 80);
    digitalWrite(PIN_LED_R, LOW);
  } else if (response.indexOf("TOKEN_INCONNU") >= 0) {
    Serial.println("[STATUS] -> TOKEN INCONNU (Badge non enregistre)");
    digitalWrite(PIN_LED_R, HIGH);
    beep(2, 200, 100);
    delay(400);
    digitalWrite(PIN_LED_R, LOW);
  } else if (response.indexOf("SEANCE_CLOTUREE") >= 0) {
    Serial.println("[STATUS] -> AUCUNE SEANCE ACTIVE (Demarrez une seance sur le dashboard)");
    digitalWrite(PIN_LED_R, HIGH);
    beep(3, 120, 80);
    digitalWrite(PIN_LED_R, LOW);
  } else if (response.indexOf("IGNORE") >= 0) {
    Serial.println("[STATUS] -> IGNORE (Cliquez sur 'Simulate motion' sur le PIR avant de badger)");
    flashLed(PIN_LED_R, 400);
  } else {
    Serial.println("[STATUS] -> Reponse inattendue");
    flashLed(PIN_LED_R, 400);
  }
  Serial.println("--------------------------------------------------\n");
}
