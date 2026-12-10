// ==============================================================================
// Borne reelle : ESP8266 (NodeMCU / D1 Mini) + RFID RC522 + PIR + LEDs + Buzzer
// Projet IoT S5 - Groupe 18 (Faculte des Sciences Semlalia - Marrakech)
// Compatible avec server.py (reseau Wi-Fi local, sans Cloudflare)
// ==============================================================================
// Bibliotheques requises dans Arduino IDE :
//   1. Carte : "NodeMCU 1.0 (ESP-12E Module)" (ou "LOLIN(WEMOS) D1 R2 & mini")
//   2. Bibliotheque : "MFRC522" par GithubCommunity (Gestionnaire de bibliotheques)
// ==============================================================================

#include <ESP8266WiFi.h>
#include <ESP8266HTTPClient.h>
#include <WiFiClient.h>
#include <SPI.h>
#include <MFRC522.h>

// ---------- Configuration Wi-Fi & Serveur ----------
const char* WIFI_SSID  = "Orange-8DC8";         // <-- Mettez le nom de votre Wi-Fi
const char* WIFI_PASS  = "4BF4V2A55W";   // <-- Mettez le mot de passe Wi-Fi
const char* SERVER_URL = "http://192.168.0.11:8080/api/scan"; // IP du PC (verifiez avec 'ipconfig')
const char* DEVICE_KEY = "iot-groupe18";        // Doit correspondre a DEVICE_KEY dans server.py

// Mettre a false pour tester uniquement le RFID sans capteur PIR
const bool USE_PIR = false;

// ---------- Broches ESP8266 (numeros GPIO compatibles NodeMCU & Generic) ----------
#define RST_PIN    0    // D3 -> GPIO 0  (RC522 RST)
#define SS_PIN     4    // D2 -> GPIO 4  (RC522 SDA / SS)
// SCK = D5 (GPIO 14), MISO = D6 (GPIO 12), MOSI = D7 (GPIO 13)

const int PIN_PIR    = 16;  // D0 -> GPIO 16 (Capteur PIR HC-SR501 OUT)
const int PIN_LED_V  = 5;   // D1 -> GPIO 5  (LED Verte + 220 ohm)
const int PIN_LED_R  = 2;   // D4 -> GPIO 2  (LED Rouge + 220 ohm)
const int PIN_BUZZER = 15;  // D8 -> GPIO 15 (Buzzer +)

MFRC522 mfrc522(SS_PIN, RST_PIN);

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
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  int essais = 0;
  while (WiFi.status() != WL_CONNECTED && essais < 30) {
    delay(300);
    Serial.print(".");
    essais++;
  }
  Serial.println(WiFi.status() == WL_CONNECTED ? " [OK]" : " [ECHEC]");
}

String lireUidHex() {
  String uid = "";
  for (byte i = 0; i < mfrc522.uid.size; i++) {
    if (mfrc522.uid.uidByte[i] < 0x10) {
      uid += "0";
    }
    uid += String(mfrc522.uid.uidByte[i], HEX);
  }
  uid.toUpperCase();
  return uid;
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
  Serial.println("  SYSTEME DE PRESENCE RFID - ESP8266 REEL (GRP 18)");
  Serial.println("==================================================");

  // 1) Initialisation SPI + RC522
  SPI.begin();
  mfrc522.PCD_Init();
  delay(100);
  byte ver = mfrc522.PCD_ReadRegister(mfrc522.VersionReg);
  Serial.print("[RFID] Version RC522 : 0x");
  Serial.println(ver, HEX);
  if (ver == 0x00 || ver == 0xFF) {
    Serial.println("[ERREUR] RC522 non detecte ! Verifiez 3.3V, GND, RST(D3), SDA(D2), SCK(D5), MISO(D6), MOSI(D7).");
  } else {
    Serial.println("[OK] Lecteur RC522 pret.");
  }

  // 2) Connexion Wi-Fi
  Serial.print("[WIFI] Connexion a ");
  Serial.print(WIFI_SSID);
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  while (WiFi.status() != WL_CONNECTED) {
    delay(400);
    Serial.print(".");
  }
  Serial.println("\n[OK] WiFi connecte ! IP ESP8266 : " + WiFi.localIP().toString());
  Serial.println("[INFO] Serveur cible : " + String(SERVER_URL));
  Serial.println(USE_PIR ? "[INFO] Mode PIR : ACTIF (fenetre 8s)" : "[INFO] Mode PIR : DESACTIVE (test RFID seul)");
  Serial.println("Approchez un badge RFID du lecteur RC522...\n");

  beep(1, 80);
}

void loop() {
  if (USE_PIR && digitalRead(PIN_PIR) == HIGH) {
    if (dernierMouvement == 0 || (millis() - dernierMouvement > 4000)) {
      Serial.println("[PIR] Mouvement detecte ! Pret pour le scan du badge...");
    }
    dernierMouvement = millis();
  }

  // Attendre un nouveau badge RFID
  if (!mfrc522.PICC_IsNewCardPresent() || !mfrc522.PICC_ReadCardSerial()) {
    delay(50);
    return;
  }

  String uid = lireUidHex();
  mfrc522.PICC_HaltA();
  mfrc522.PCD_StopCrypto1();

  bool pirActif = (!USE_PIR) || ((dernierMouvement != 0) && (millis() - dernierMouvement < 8000));

  Serial.println("\n--------------------------------------------------");
  Serial.print("[SCAN] UID lu : ");
  Serial.print(uid);
  Serial.print(" | PIR actif : ");
  Serial.println(pirActif ? "OUI" : "NON");

  if (!pirActif) {
    Serial.println("[INFO] Aucun mouvement PIR recent -> le serveur va ignorer ce scan.");
  }

  verifierWiFi();

  String jsonBody = "{\"uid\":\"" + uid + "\",\"pir\":" + (pirActif ? "true" : "false") + "}";

  WiFiClient client;
  HTTPClient http;
  http.setTimeout(8000);

  int httpCode = -1;
  String response = "";

  if (http.begin(client, SERVER_URL)) {
    http.addHeader("Content-Type", "application/json");
    http.addHeader("X-Device-Key", DEVICE_KEY);
    httpCode = http.POST(jsonBody);
    response = (httpCode > 0) ? http.getString() : "";
    http.end();
  } else {
    Serial.println("[ERREUR] URL invalide : " + String(SERVER_URL));
    flashLed(PIN_LED_R, 600);
    beep(3, 100, 80);
    delay(1500);
    return;
  }

  Serial.println("[HTTP] Code retour : " + String(httpCode));
  if (httpCode <= 0) {
    Serial.println("[DETAIL] " + http.errorToString(httpCode));
    Serial.println("[ERREUR] Serveur inaccessible. Verifiez que server.py tourne et que le PC/ESP sont sur le meme Wi-Fi.");
    flashLed(PIN_LED_R, 800);
    beep(3, 150, 100);
  } else {
    Serial.println("[SERVEUR] " + response);
    if (response.indexOf("A_L_HEURE") >= 0) {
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
      Serial.println("[STATUS] -> TOKEN INCONNU (Enregistrez ce badge via '+ Associer' sur le dashboard !)");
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
      Serial.println("[STATUS] -> IGNORE (Passez la main devant le PIR avant de badger)");
      flashLed(PIN_LED_R, 400);
    } else {
      Serial.println("[STATUS] -> Reponse inattendue");
      flashLed(PIN_LED_R, 400);
    }
  }
  Serial.println("--------------------------------------------------\n");
  delay(1500);
}
