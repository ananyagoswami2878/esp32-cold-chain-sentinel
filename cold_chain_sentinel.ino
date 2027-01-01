#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Adafruit_BME280.h>
#include <WiFi.h>
#include <WebServer.h>
#include <Preferences.h>   // Built-in Flash/NVS storage library

// Wi-Fi Access Point credentials
const char* ssid = "ColdChain-Monitor";
const char* password = "";

// Pin definitions (ESP32-DevKitC V4)
#define LED_OK    25   // Green LED (Compliant)
#define LED_ALERT 26   // Red LED (Breach / Alarm)
#define BTN_ACK   27   // Push-button (Acknowledge & Reset)

// WHO/CDC Cold-chain thresholds (°C)
const float MIN_TEMP = 2.0;
const float MAX_TEMP = 8.0;

// Hardware & storage objects
Adafruit_SSD1306 display(128, 64, &Wire, -1);
Adafruit_BME280 bme;
WebServer server(80);
Preferences prefs;

// State variables (backed by Flash/NVS)
float currentTemp = 5.0;
float minRecorded = 999.0;
float maxRecorded = -999.0;
bool inBreach = false;
bool breachLatched = false;
unsigned long breachSeconds = 0;
unsigned long breachEvents = 0;
unsigned long lastSampleMs = 0;
bool blinkState = false;

void saveState() {
  prefs.putBool("latched", breachLatched);
  prefs.putULong("bSec", breachSeconds);
  prefs.putULong("bEvt", breachEvents);
  prefs.putFloat("minT", minRecorded);
  prefs.putFloat("maxT", maxRecorded);
}

void loadState() {
  prefs.begin("coldchain", false);
  breachLatched = prefs.getBool("latched", false);
  breachSeconds = prefs.getULong("bSec", 0);
  breachEvents  = prefs.getULong("bEvt", 0);
  minRecorded   = prefs.getFloat("minT", 999.0);
  maxRecorded   = prefs.getFloat("maxT", -999.0);
}

void resetLog() {
  breachLatched = false;
  breachSeconds = 0;
  breachEvents = 0;
  minRecorded = currentTemp;
  maxRecorded = currentTemp;
  saveState();
}

void handleRoot() {
  String statusText = inBreach ? "ACTIVE BREACH" : (breachLatched ? "BREACH LATCHED" : "COMPLIANT");
  String statusColor = inBreach ? "#e74c3c" : (breachLatched ? "#f39c12" : "#2ecc71");

  String html = "<!DOCTYPE html><html><head><meta name='viewport' content='width=device-width,initial-scale=1'>";
  html += "<meta http-equiv='refresh' content='2'>";
  html += "<style>body{font-family:sans-serif;text-align:center;background:#111;color:#eee;padding:20px;}";
  html += ".card{background:#1e1e1e;padding:20px;border-radius:12px;max-width:340px;margin:auto;box-shadow:0 4px 12px rgba(0,0,0,0.5);}";
  html += ".badge{display:inline-block;padding:6px 14px;border-radius:20px;font-weight:bold;background:" + statusColor + ";color:#fff;}";
  html += "button{margin-top:16px;padding:10px 20px;border:none;border-radius:8px;background:#3498db;color:#fff;font-size:15px;cursor:pointer;}";
  html += ".note{font-size:12px;color:#888;margin-top:10px;}</style></head><body>";
  html += "<div class='card'><h2>Cold-Chain Sentinel</h2>";
  html += "<p class='badge'>" + statusText + "</p>";
  html += "<h1>" + String(currentTemp, 1) + " &deg;C</h1>";
  html += "<p>Target Range: <b>2.0&deg;C &ndash; 8.0&deg;C</b></p>";
  html += "<p>Min / Max: " + String(minRecorded, 1) + "&deg;C / " + String(maxRecorded, 1) + "&deg;C</p>";
  html += "<p>Breach Events: <b>" + String(breachEvents) + "</b> | Out of Range: <b>" + String(breachSeconds) + " s</b></p>";
  html += "<form action='/ack' method='POST'><button type='submit'>Acknowledge &amp; Reset Log</button></form>";
  html += "<p class='note'>&#128274; Flash/NVS Persistence Active</p>";
  html += "</div></body></html>";

  server.send(200, "text/html", html);
}

void handleAck() {
  if (!inBreach) {
    resetLog();
  }
  server.sendHeader("Location", "/");
  server.send(303);
}

void updateOLED() {
  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);
  display.setCursor(0, 0);
  display.println("COLD-CHAIN SENTINEL");
  display.drawLine(0, 10, 127, 10, SSD1306_WHITE);

  display.setTextSize(2);
  display.setCursor(0, 16);
  display.print(currentTemp, 1);
  display.println(" C");

  display.setTextSize(1);
  display.setCursor(0, 38);
  if (inBreach) {
    display.println("STATUS: ACTIVE BREACH");
  } else if (breachLatched) {
    display.println("STATUS: BREACH LOGGED");
  } else {
    display.println("STATUS: COMPLIANT");
  }

  display.setCursor(0, 52);
  display.print("Out: ");
  display.print(breachSeconds);
  display.print("s | Evt: ");
  display.print(breachEvents);
  display.display();
}

void setup() {
  Serial.begin(115200);
  pinMode(LED_OK, OUTPUT);
  pinMode(LED_ALERT, OUTPUT);
  pinMode(BTN_ACK, INPUT_PULLUP);

  loadState();
  Serial.println("Loaded from Flash -> Latched: " + String(breachLatched) +
                 ", Out: " + String(breachSeconds) + "s, Events: " + String(breachEvents));

  Wire.begin(21, 22);
  if (!display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) {
    Serial.println("OLED init failed");
  }
  if (!bme.begin(0x76)) {
    Serial.println("BME280 init failed");
  }

  WiFi.softAP(ssid, password);
  Serial.print("Dashboard IP: http://");
  Serial.println(WiFi.softAPIP());

  server.on("/", HTTP_GET, handleRoot);
  server.on("/ack", HTTP_POST, handleAck);
  server.begin();
}

void loop() {
  server.handleClient();

  if (digitalRead(BTN_ACK) == LOW && !inBreach && breachLatched) {
    resetLog();
    delay(200);
  }

  if (millis() - lastSampleMs >= 1000) {
    lastSampleMs = millis();
    currentTemp = bme.readTemperature();

    bool changed = false;
    if (currentTemp < minRecorded) { minRecorded = currentTemp; changed = true; }
    if (currentTemp > maxRecorded) { maxRecorded = currentTemp; changed = true; }

    bool currentlyOut = (currentTemp < MIN_TEMP || currentTemp > MAX_TEMP);
    if (currentlyOut && !inBreach) {
      breachEvents++;
      changed = true;
    }
    inBreach = currentlyOut;

    if (inBreach) {
      breachLatched = true;
      breachSeconds++;
      changed = true;
      blinkState = !blinkState;
      digitalWrite(LED_OK, LOW);
      digitalWrite(LED_ALERT, blinkState ? HIGH : LOW);
    } else if (breachLatched) {
      digitalWrite(LED_OK, LOW);
      digitalWrite(LED_ALERT, HIGH);
    } else {
      digitalWrite(LED_OK, HIGH);
      digitalWrite(LED_ALERT, LOW);
    }

    if (changed) {
      saveState();
    }

    updateOLED();
  }
}
