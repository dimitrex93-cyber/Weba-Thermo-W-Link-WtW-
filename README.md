# weba-thermo-w-link
Intelligente W-Bus Steuerung für Webasto Thermo Top V im VW Touran 1T. 433 MHz Funkstart, 30-Minuten-Timer, OLED mit Temperatur &amp; Batterie-Status, DeepSleep-Modus. 3-Modul-Architektur (Motorraum/Innenraum), originale Fahrzeugverkabelung bleibt erhalten. Kostengünstige Telestart-Alternative zum Selberbauen. #DIY #Webasto #VW


# Weba Thermo W-Link – Intelligente W-Bus Steuerung
**Für Webasto Thermo Top V (z.B. VW Touran 1T)**

Eine selbstgebaute, kostengünstige und hochintelligente Steuerung für Webasto Standheizungen als Alternative zum teuren Telestart. Das System besteht aus einer 2-Modul-Architektur (Kraftwerk & Cockpit), die über ein standardmäßiges RJ45-Netzwerkkabel (Patchkabel) verbunden wird. 

## 1. Systemarchitektur & Hardware

Um Störungen durch den Fahrzeugmotor und die Wasserpumpe zu vermeiden, ist das System in zwei Gehäuse aufgeteilt:

### Gehäuse 1: "Das Kraftwerk" (Motorraum / Batterienähe)
Hier passiert die eigentliche Arbeit. Dieses Gehäuse wird versteckt verbaut.
* **Gehirn:** ESP8266 (NodeMCU).
* **Strommessung:** INA226-Modul (misst Batteriespannung und Stromverbrauch exakt).
* **W-Bus Kommunikation:** L9637D oder SI9241A Chip (übersetzt die Signale für die Webasto).
* **Stromversorgung:** Step-Down-Wandler (12V auf 5V/3.3V).
* **Sicherheit:** Abgesichert durch 5x20mm Keramik-/Glas-Feinsicherungen (2A) direkt am 12V-Abgriff und vor dem Step-Down-Wandler.

### Gehäuse 2: "Das Cockpit" (Innenraum)
Das reine Anzeige- und Bedienmodul für den Wohnraum/Fahrgastraum.
* **Anzeige:** 128x64 OLED-Display für Status, Countdown und Sensordaten.
* **Umweltsensoren:** AHT20 (Temperatur & Luftfeuchtigkeit) und BMP280 (Luftdruck).
* **Bedienung:** Taster zum manuellen Starten und Status-LEDs.

### Die Verbindung: Der RJ45 "Twisted Pair" Trick
Um den I2C-Bus (Display und Sensoren) über mehrere Meter stabil zu übertragen, wird ein 8-adriges RJ45-Kabel genutzt. Die verdrillten Adernpaare schirmen Störungen ab:
* **Paar 1 (Orange):** I2C Daten (SDA) + Masse (GND)
* **Paar 2 (Grün):** I2C Takt (SCL) + Masse (GND)
* **Paar 3 (Blau):** Stromversorgung (3.3V/5V) + Masse (GND)
* **Paar 4 (Braun):** Taster-Signal (Wake/Start) + Status-LED

---

## 2. Software-Logik & Sicherheit

Der Code läuft **nicht** im DeepSleep, sondern in einer durchgehenden Endlosschleife (`loop`). Das hat entscheidende Vorteile für die Stabilität des W-Bus:

1. **Der 30-Minuten-Timer:** Die Heizung läuft maximal 30 Minuten. Die Zeit wird präzise über die interne Uhr des ESP (`millis()`) heruntergezählt, ohne das System zu blockieren.
2. **Der "Heartbeat" (alle 5 Minuten):** Der ESP prüft während des Betriebs, ob die Heizung tatsächlich läuft — nicht per W-Bus-Abfrage (die würde die laufende Heizung stören), sondern über die Strommessung des INA226. Zieht die Heizung über mehrere Heartbeats keine Leistung, landet das als `ERR_HEATER_NO_POWER` im Fehler-Log.
3. **Der Hard-Stop:** Nach exakt 30 Minuten (oder bei manueller Abschaltung / Unterspannung) feuert der ESP einen harten W-Bus-Stopp-Befehl und legt das Display schlafen. **Schlägt der Stopp fehl, bleibt der Zustand "Heizung läuft"** und der Befehl wird alle 15 Sekunden wiederholt — die Firmware tut nie so, als wäre die Heizung aus.
4. **Batterieschutz:** Unterspannung löst den Zwangsstopp aus — `BATTERY_CRITICAL_VOLTAGE` 9,5 V (Stopp), `BATTERY_LOW_VOLTAGE` 10,5 V (Warnung), konfiguriert in `include/config.h`.
5. **Fehlerbehandlung ohne Stillstand:** Ein fehlgeschlagener Start/Stopp legt das Gerät nicht mehr lahm. Sensoren, Display, Batterieüberwachung und die ESP-NOW-Fernbedienung laufen weiter; der Befehl wird alle 15 Sekunden wiederholt (`FAULT_RETRY_INTERVAL_MS`) und der Fehler im Log vermerkt. Ein STOP von der Fernbedienung wird dabei sofort ausgeführt.

---

## 3. Die Blackbox (Log-Manager)

Das System verfügt über einen eingebauten Datenlogger. Der ESP8266 nutzt seinen internen Flash-Speicher (LittleFS) wie eine kleine Festplatte. 

* **Telemetrie:** Alle wichtigen Daten (Spannung, Strom, Temperatur, Restzeit) werden regelmäßig in einer CSV-Datei (z.B. `/logs/telemetry_2026-03.csv`) gespeichert.
* **Fehlerspeicher:** Startabbrüche, Kommunikationsfehler mit dem Brenner oder Unterspannung werden separat im Fehler-Log gesammelt. 
* **Vorteil:** Auch wenn die Autobatterie abgeklemmt wird, bleiben die Daten auf dem Chip erhalten. Sie können später zur Diagnose von Verschleiß (z.B. defekter Glühstift oder schwächelnde Batterie) ausgewertet werden.

---

## 4. Bedienung

* **Einschalten:** Taster drücken oder per 433 MHz Funkfernbedienung (simuliert einen Tastendruck).
* **Startsequenz:** Das System bootet, das Webasto-Logo erscheint auf dem OLED, die Sensoren werden initialisiert.
* **Heizbetrieb:** Das Display zeigt im Wechsel die Restzeit animiert an oder rotiert durch die Status-Seiten (Temperatur, Batterie, Status).
* **Abschalten:** Vorzeitiges Abschalten jederzeit durch erneuten Tastendruck möglich.

---

## 5. ESP-NOW Migrationsvorbereitung (ESP8266 <-> ESP32-C3)

Die Firmware enthaelt eine ESP-NOW-Bruecke fuer die smarte Fernbedienung (ESP32-C3, Weba-Remote).

* Feature-Flag: `ENABLE_ESPNOW_LINK` in `include/config.h` (stand 04.08.2026: `1` = aktiv, der Link ist in Betrieb).
* Fernbedienungsdaten: Innenraumtemperatur, Batteriespannung, Batterieleistung, Restlaufzeit, Heizstatus.
* Befehle von der Fernbedienung: Start, Stop, Status anfordern.

Details zur Kopplung siehe Abschnitt 8 (ESP-NOW Kopplung mit Weba-Remote).

---

## 6. Pinout (ESP8266 NodeMCU)

* `D8` (`GPIO15`): W-Bus TX
* `D7` (`GPIO13`): W-Bus RX
* `D6` (`GPIO12`): I2C SDA (RJ45 / Display / Sensoren)
* `D5` (`GPIO14`): I2C SCL (RJ45 / Display / Sensoren)
* `D2` (`GPIO4`): LED Green
* `D1` (`GPIO5`): LED Yellow
* `RST`: 433 MHz Wake (Optokoppler)

## 7. Build & Flash

### Build

```bash
pio run -e esp8266
```

### Upload

```bash
pio run -t upload -e esp8266 --upload-port /dev/ttyUSB0
```

### Serial Monitor

```bash
pio device monitor -b 115200 --port /dev/ttyUSB0
```

### Serien-Konsole im Betrieb

Während das Gerät läuft, versteht die Firmware diese Befehle (jeweils mit Enter):

- `DEBUG?` – Messwerte, Heizstatus und kumulierte Energie ausgeben
- `STATUS?` – kompakte Zustandszeile inkl. Fehlerzustand (`fault=`) und ESP-NOW-Link
- `TIME?` – logische Zeit als Datum/Uhrzeit
- `SETUNIX=<unix>` – Unix-Zeit setzen (wird im RTC-Speicher gehalten)

In den ersten 1,2 Sekunden nach dem Start werden `SETUNIX=` und `TIME?` ebenfalls angenommen.

## 8. ESP-NOW Kopplung (mit Weba-Remote)

In `include/config.h` muessen folgende Werte passen:

* `ENABLE_ESPNOW_LINK 1`
* `ESPNOW_WIFI_CHANNEL` identisch auf beiden Geraeten
* `ESPNOW_REMOTE_PEER_MAC_*` = MAC des ESP32-C3

## 9. Release

Dieses Repository ist fuer den initialen gemeinsamen Stand mit ESP32-C3-Remote als `v1.0.0` vorgesehen.
