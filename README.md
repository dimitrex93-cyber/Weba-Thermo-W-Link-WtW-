# weba-thermo-w-link
Intelligente W-Bus Steuerung für Webasto Thermo Top V im VW Touran 1T. ESP-NOW-Fernbedienung (Weba-Remote), 30-Minuten-Timer, OLED mit Temperatur &amp; Batterie-Status, Blackbox-Logging. 2-Modul-Architektur (Kraftwerk/Kommunikation + Cockpit/Gehirn), originale Fahrzeugverkabelung bleibt erhalten. Kostengünstige Telestart-Alternative zum Selberbauen. #DIY #Webasto #VW


# Weba Thermo W-Link – Intelligente W-Bus Steuerung
**Für Webasto Thermo Top V (z.B. VW Touran 1T)**

Eine selbstgebaute, kostengünstige und hochintelligente Steuerung für Webasto Standheizungen als Alternative zum teuren Telestart. Das System besteht aus zwei Modulen (Kraftwerk & Cockpit), die über ein standardmäßiges RJ45-Netzwerkkabel (Patchkabel) verbunden werden, plus einer ESP-NOW-Fernbedienung (Weba-Remote, eigenes Repository).

## 1. Systemarchitektur & Hardware (Architektur v6)

Um Störungen durch den Fahrzeugmotor und die Wasserpumpe zu vermeiden, ist das System in zwei Gehäuse aufgeteilt:

### Gehäuse 1: "Das Kraftwerk" (Motorraum / Batterienähe) – KEIN MCU
Das Kraftwerk stellt nur noch Kommunikation und Stromversorgung bereit:
* **W-Bus Kommunikation:** SI9241A (SOP-8) übersetzt die Logikpegel vom Cockpit für die Webasto; TX/CS über 2N7002-Levelshifter (ESP 3,3 V → 5 V), RX über 10k/15k-Spannungsteiler.
* **Strommessung:** INA226-Modul (misst Batteriespannung und Stromverbrauch exakt; I²C läuft über RJ45 zum Cockpit).
* **Stromversorgung:** 12 V → Sicherung F1 (2 A) → SS54-Verpolschutz → 2×100 µF → Buck 12V→5V → Sicherung F2 (1 A) → RJ45 (5 V fürs Cockpit).
* **Sicherheit:** Alle 5x20-mm-Feinsicherungen sitzen hier (2 A am 12-V-Abgriff, 1 A am 5-V-Ausgang).

### Gehäuse 2: "Das Cockpit" (Innenraum) – das Gehirn
Das Cockpit trägt die komplette Intelligenz (diese Firmware läuft hier):
* **Gehirn:** ESP8266-0,96"-OLED-Modul (HW-364A, NodeMCU-30-Pin-Layout).
* **Anzeige:** 128x64 OLED (auf dem Modul, fest auf D5/D6 = GPIO14/12).
* **Umweltsensoren:** AHT20 (Temperatur & Luftfeuchtigkeit) und BMP280 (Luftdruck) auf dem externen I²C-Bus (D1/D2 = GPIO4/5).
* **Bedienung:** Taster (GPIO0): kurz = Toggle, lang (≥900 ms) = STOP; 2 Status-LEDs (GPIO16/GPIO2).

### Die Verbindung: Der RJ45 "Twisted Pair" Trick
Über ein 8-adriges RJ45-Kabel laufen Logikpegel und Versorgung:
* **Pin 1/2:** 5 V + GND (Kraftwerk → Cockpit)
* **Pin 3/4:** W-Bus TX/RX (Cockpit ↔ SI9241A im Kraftwerk)
* **Pin 5/6:** I²C SDA/SCL (INA226 im Kraftwerk; 2,2-k-Pull-ups auf Cockpit-Seite)
* **Pin 7/8:** GND / frei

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

* **Einschalten:** Taster am Cockpit drücken (kurz = Toggle) oder per Weba-Remote über ESP-NOW.
* **Startsequenz:** Das System bootet, das Webasto-Logo erscheint auf dem OLED, die Sensoren werden initialisiert.
* **Heizbetrieb:** Das Display zeigt im Wechsel die Restzeit animiert an oder rotiert durch die Status-Seiten (Temperatur, Batterie, Status).
* **Abschalten:** Vorzeitiges Abschalten jederzeit durch erneuten Tastendruck (lang ≥900 ms erzwingt STOP) oder per Remote.
* **Hinweis v6:** Der frühere 433-MHz-Funkstart existiert nicht mehr. Ein RST-Tastendruck am Board löst KEINEN Heizungs-Toggle aus.

---

## 5. ESP-NOW Migrationsvorbereitung (ESP8266 <-> ESP32-C3)

Die Firmware enthaelt eine ESP-NOW-Bruecke fuer die smarte Fernbedienung (ESP32-C3, Weba-Remote).

* Feature-Flag: `ENABLE_ESPNOW_LINK` in `include/config.h` (stand 04.08.2026: `1` = aktiv, der Link ist in Betrieb).
* Fernbedienungsdaten: Innenraumtemperatur, Batteriespannung, Batterieleistung, Restlaufzeit, Heizstatus.
* Befehle von der Fernbedienung: Start, Stop, Status anfordern.

Details zur Kopplung siehe Abschnitt 8 (ESP-NOW Kopplung mit Weba-Remote).

---

## 6. Pinout (ESP8266 HW-364A-OLED-Modul, NodeMCU-30-Pin-Layout)

* `D8` (`GPIO15`): W-Bus TX (über 2N7002-Levelshifter im Kraftwerk → SI9241A)
* `D7` (`GPIO13`): W-Bus RX (vom SI9241A über 10k/15k-Teiler)
* `D6` (`GPIO12`): OLED SW-I²C Data (fest auf dem Modul)
* `D5` (`GPIO14`): OLED SW-I²C Clock (fest auf dem Modul)
* `D2` (`GPIO4`): externer I²C SDA (AHT20, BMP280, INA226 über RJ45)
* `D1` (`GPIO5`): externer I²C SCL
* `D0` (`GPIO16`): LED Green
* `D4` (`GPIO2`): LED Yellow
* `D3` (`GPIO0`): Taster (INPUT_PULLUP; P2-PCB: 10-k-Pull-up, Boot-Strapping)
* `RST`: nur Reset – kein Heizungs-Trigger mehr (v6)

## 7. Build & Flash

### Build

```bash
pio run -e esp8266            # normaler Build (WORKBENCH_MODE=0)
pio run -e esp8266-bench      # Schreibtisch-Test: WORKBENCH_MODE=1 per Build-Flag
pio run -e esp8266-release    # Release: Debug-Logging aus
```

Der Bench-Env setzt `-DWORKBENCH_MODE=1` – in `include/Workbench_mode.h` selbst bleibt 0 (Fahrzeug-Konfiguration).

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
* `ESPNOW_REMOTE_PEER_MAC_*` = MAC des ESP32-C3 (Remote)
* Im Remote-Repo: `HEATER_PEER_MAC_*` = MAC dieses Cockpit-Boards (`esptool.py read_mac`)

## 9. Release

Dieses Repository ist fuer den initialen gemeinsamen Stand mit ESP32-C3-Remote als `v1.0.0` vorgesehen.
