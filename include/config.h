#ifndef CONFIG_H
#define CONFIG_H

// ============================================================
// PIN DEFINITIONS (Architektur v6: Cockpit = HW-364A-OLED-Modul)
// ============================================================
// Architektur v6 (23.12.2026): Das Cockpit ist das Gehirn (ESP8266).
// Kraftwerk hat KEINEN MCU – W-Bus läuft als Logikpegel über RJ45:
//   TX (GPIO15) -> 2N7002-Levelshifter im Kraftwerk -> SI9241A TX+CS
//   RX (GPIO13) <- Spannungsteiler 10k/15k <- SI9241A RX
// Der alte 433-MHz-Wake existiert nicht mehr; das Cockpit läuft
// dauerhaft (Versorgung 5 V über RJ45, ESP-NOW muss erreichbar sein).
#define W_BUS_TX D8                  // SoftwareSerial TX zu SI9241A (GPIO15)
#define W_BUS_RX D7                  // SoftwareSerial RX von SI9241A (GPIO13)

// ============================================================
// ESP-NOW LINK (ESP8266 <-> ESP32-C3 remote)
// ============================================================
// Aktiv (1): Der Link zum ESP32-C3-Remote ist in Betrieb.
// (Kommentar/README angepasst am 04.08.2026 – vorher hieß es
//  „Disabled by default", obwohl der Wert auf 1 stand.)
#define ENABLE_ESPNOW_LINK 1
#define ESPNOW_WIFI_CHANNEL 13
#define ESPNOW_STATUS_INTERVAL_S 5

// Set the ESP32-C3 MAC here when available.
#define ESPNOW_REMOTE_PEER_MAC_0 0xE0
#define ESPNOW_REMOTE_PEER_MAC_1 0x72
#define ESPNOW_REMOTE_PEER_MAC_2 0xA1
#define ESPNOW_REMOTE_PEER_MAC_3 0x6E
#define ESPNOW_REMOTE_PEER_MAC_4 0x24
#define ESPNOW_REMOTE_PEER_MAC_5 0x5C

// ============================================================
// I2C CONFIGURATION
// ============================================================
// v6: Zwei getrennte Busse!
//  - OLED des HW-364A-Boards: fest auf D5/D6 (GPIO14/12), als U8g2 SW_I2C
//    in display_manager.h (belegt KEIN Wire; bei manchen Boards vertauscht
//    -> Init-Probe in display_manager.h).
//  - Externer Bus (AHT20, BMP280, INA226 über RJ45): D1/D2 (GPIO5/4),
//    Arduino-Default, 2,2-k-Pull-ups an 3V3.
// ACHTUNG (Review 04.08.2026): Die alten Werte waren gegeneinander
// vertauscht (14/12). Für v6 gilt: 12/14 sind NUR noch OLED (SW_I2C).
#define I2C_SDA 4                    // SDA externer Bus – GPIO4 (D2)
#define I2C_SCL 5                    // SCL externer Bus – GPIO5 (D1)
#define OLED_SW_SCL 12               // OLED SW_I2C Clock – GPIO12 (D6)
                                     // Hardware-Wahrheit (I2C-Scan 01.01.2027):
                                     // das HW-364A-OLED antwortet auf 0x3C NUR bei
                                     // SCL=12/SDA=14 — vorher (14/12) war es vertauscht
                                     // und blieb dunkel, weil SW_I2C-begin() den ACK
                                     // nie prüft (u8g2 verwirft das Bit).
#define OLED_SW_SDA 14               // OLED SW_I2C Data  – GPIO14 (D5)
#define OLED_ADDR 0x3C               // SSD1306 I2C address
// Die I2C adresse wird nicht genutzt, die standard adresse im OLED wird verwendet
// ============================================================
// RJ45 LED PINS + TASTER (v6)
// ============================================================
// GPIO4/5 sind jetzt der externe I2C-Bus -> LEDs mussten umziehen.
// GPIO16 (D0): kein Pull-up, Deep-Sleep-Pin (ungenutzt, Deep Sleep ist aus).
// GPIO2 (D4):  ggf. parallele Onboard-LED des Moduls (spiegelt dann mit).
#define LED_GREEN  16                // Green LED – power indicator (GPIO16 / D0)
#define LED_YELLOW 2                 // Yellow LED – W-Bus activity   (GPIO2 / D4)
#define BUTTON_PIN 0                 // Taster – GPIO0 (D3), INPUT_PULLUP;
                                     // Flash-Modus-Taste wie NodeMCU: am P2-PCB
                                     // 10-k-Pull-up an 3V3 vorsehen
#define BUTTON_DEBOUNCE_MS 25        // Prellfilter (wie Weba-Remote, Review 08.12.2026)
#define BUTTON_LONG_PRESS_MS 900     // >= 900 ms: STOP (Remote-Semantik)

// ============================================================
// DEEP SLEEP / WAKE HARDWARE NOTES (v6)
// ============================================================
// Deep Sleep ist deaktiviert (ESP hing sich historisch auf). Das Cockpit
// läuft dauerhaft: 5 V kommen über RJ45 vom Kraftwerk, ESP-NOW vom Remote
// muss jederzeit empfangen werden. Der alte 433-MHz-Wake (Optokoppler auf
// RST) existiert in v6 nicht mehr – ein RST-Tastendruck löst KEINEN
// Heizungs-Toggle aus (siehe handleWakeReason in main_optimized.cpp).

// ============================================================
// TIMING CONFIGURATION (seconds)
// ============================================================
#define NORMAL_SLEEP_S 60            // Deep sleep when inactive
#define ACTIVE_SLEEP_S 15            // Deep sleep when heating active (Variant 2: short wakeups)
#define HEATING_DURATION_S 1800      // 30 minutes total heating time
#define HEATER_HEARTBEAT_INTERVAL_S 300 // Every 5 minutes: alive ping while heating
#define DISPLAY_UPDATE_INTERVAL_S 10 // Update display every 10s when active
#define DISPLAY_TIMEOUT_S 30         // Auto-off display after 30s
#define WBUS_RESPONSE_TIMEOUT_MS 1000
#define I2C_INIT_DELAY_MS 10
#define WBUS_INIT_DELAY_MS 50
// Fehler-Latch: Statt das Gerät stillzulegen, wird der fehlgeschlagene
// Vorgang in diesem Intervall wiederholt (siehe main_optimized.cpp).
#define FAULT_RETRY_INTERVAL_MS 15000

// ============================================================
// SERIAL & I2C CONFIGURATION
// ============================================================
#define WBUS_BAUD 2400
#define I2C_CLOCK 100000
#define SERIAL_BAUD 115200

// ============================================================
// SENSOR CALIBRATION
// ============================================================
#define INA226_ADDR 0x40
#define INA226_SHUNT_RESISTOR 0.01f  // 0.01 Ohm shunt
#define INA226_MAX_CURRENT 20.0f      // Max 20A for calibration

// ============================================================
// BATTERY THRESHOLDS
// ============================================================
#define BATTERY_LOW_VOLTAGE 10.5f
#define BATTERY_CRITICAL_VOLTAGE 9.5f

// ============================================================
// HEIZUNGS-PLAUSIBILITÄT
// ============================================================
// isHeaterReady(true) kann die laufende Heizung nicht abfragen, ohne sie
// zu stören. Ersatz: über den INA226 prüfen, ob überhaupt Strom fließt.
// Erst nach mehreren Heartbeats ohne Leistung wird geloggt (kein Stopp!).
#define HEATER_MIN_POWER_W 20.0f
#define HEATER_POWER_CHECK_MISSES 3

// ============================================================
// SENSOR UPDATE INTERVALS
// ============================================================
#define TEMP_READ_INTERVAL_S 10      // Read temp every 10s when inactive
#define TEMP_READ_INTERVAL_ACTIVE_S 5 // Read every 5s when heating
#define BATTERY_READ_INTERVAL_S 5    // Always read battery every 5s

// ============================================================
// DISPLAY BUFFER SIZE
// ============================================================
#define DISPLAY_BUFFER_SIZE 24

// ============================================================
// CRC & DATA VALIDATION
// ============================================================
#define CRC32_POLY 0xEDB88320
#define CRC32_INIT 0xffffffff

// ============================================================
// ENERGY TRACKING
// ============================================================
#define ENERGY_TRACKING_ENABLED 1
#define ENERGY_LOG_INTERVAL_S 60

// ============================================================
// DEBUG FLAGS  (defaults – overridable via platformio.ini build_flags)
// ============================================================
#ifndef ENABLE_SERIAL_DEBUG
  #define ENABLE_SERIAL_DEBUG 1  // default: on (overridden to 0 in release)
#endif
#ifndef DEBUG_INA226
  #define DEBUG_INA226 1         // default: on (overridden to 0 in release)
#endif
#ifndef DEBUG_SENSORS
  #define DEBUG_SENSORS 0        // default: off
#endif

#endif
