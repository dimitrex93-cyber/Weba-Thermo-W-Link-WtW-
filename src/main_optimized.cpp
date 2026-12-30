#include <Wire.h>
#include <user_interface.h>
#include <Arduino.h>
#include <time.h>

#include "config.h"
#include "types.h"
#include "ina226_optimized.h"
#include "sensors.h"
#include "display_manager.h"
#include "wbus_controller.h"
#include "power_manager.h"
#include "data_manager.h"
#include "log_manager.h"
#include "espnow_bridge.h"

// ============================================================
// DEVICE OBJECTS
// ============================================================
SensorManager sensors;
DisplayManager display;
WBUSController wbus;
PowerManager power;
DataManager data;
LogManager logger;
EspNowBridge espNow;

RuntimeState state = {0};
bool runStartupCarousel = false;
uint32_t nextCycleDueMs = 0;
uint32_t nextHeartbeatDueTick = 0;
uint32_t nextDisplayFrameDueMs = 0;

// Fehlerbehandlung (Review 08.12.2026): Das frühere Flag `latchedError`
// hielt das Gerät mit while(true) bzw. einem vorzeitigen return in loop()
// an – ohne Sensorabtastung, ohne Batterieüberwachung, ohne Reaktion auf
// die Fernbedienung. Jetzt wird der fehlgeschlagene Vorgang zyklisch
// wiederholt, während das Gerät weiterläuft.
enum FaultAction : uint8_t { FAULT_NONE = 0, FAULT_START, FAULT_STOP };
FaultAction faultAction = FAULT_NONE;
const char* faultTrigger = "";
uint32_t faultRetryDueMs = 0;
uint8_t heaterPowerMisses = 0;

// Forward declarations
void handleWakeReason(rst_info* resetInfo);
void handleButton();
void handleEspNowCommand(EspNowCommandType cmd);
void startHeatingFromRemote(const char* triggerLine1);
void stopHeatingFromRemote(const char* triggerLine1);
void handleTimerWake();
void processHeatingStatus(bool forcedStop);
void goToSleep();
void printDebugInfo();
void handleSerialTimeSync();
void handleSerialCommands();
void formatTimestamp(uint32_t logicalTime, char* out, size_t outSize);
bool commandStartHeater();
bool commandStopHeater();
void enterFault(FaultAction action, const char* trigger);
void clearFault(const char* reason);
void serviceFault();
bool checkHeaterPowerPlausible();

// ============================================================
// SETUP
// ============================================================
void setup() {
  Serial.begin(SERIAL_BAUD);
  delay(100);
  Serial.println("\n\n>>> Webasto Thermo W-Link started");

  rst_info *resetInfo = ESP.getResetInfoPtr();

  // Initialize RJ45 LEDs
  pinMode(LED_GREEN,  OUTPUT);
  pinMode(LED_YELLOW, OUTPUT);
  digitalWrite(LED_GREEN,  HIGH);  
  digitalWrite(LED_YELLOW, LOW);   

  // Taster (v6): GPIO0 mit internem Pull-up – am P2-PCB kommt zusätzlich
  // ein externer 10-k-Pull-up (Boot-Strapping: GPIO0 muss beim Booten HIGH sein).
  pinMode(BUTTON_PIN, INPUT_PULLUP);

  // Initialize subsystems
  Wire.begin(I2C_SDA, I2C_SCL);   
  Wire.setClock(I2C_CLOCK);
  
  if (!sensors.initialize()) {
    Serial.println("! Sensor initialization failed");
  }

  if (!data.initialize()) {
    Serial.println("! RTC data initialization failed");
  }
  data.recordWake(resetInfo->reason);
  
  if (!display.initialize(data.shouldKeepDisplayOn())) {
    Serial.println("! Display initialization failed");
  }

  // RST-Tastendruck am Board (REASON_EXT_SYS_RST) zeigt nur das Logo –
  // kein Heizungs-Trigger mehr (v6, 433-MHz-Wake entfallen).
  if (resetInfo->reason == REASON_EXT_SYS_RST) {
    display.showStartupLogo(1500);
  }
  
  wbus.initialize();
  // Logische Zeit + persistierte Energie übergeben (Review 04.08.2026):
  // sonst Energie-Zeitbasen-Mix und Verlust der kumulierten Energie.
  power.initialize(data.getCurrentTime(), data.getEnergy());
  if (!logger.initialize()) {
    Serial.println("! Log manager initialization failed");
  } else {
    Serial.println(">> Log manager initialized (/logs/)");
  }

  handleSerialTimeSync();

#if ENABLE_ESPNOW_LINK
  if (!espNow.initialize()) {
    Serial.println("! ESP-NOW initialization failed");
  }
#else
  Serial.println(">> ESP-NOW disabled (ENABLE_ESPNOW_LINK=0)");
#endif
  
  // Handle wake reason (Hier wird geguckt: Knöppken gedrückt? Funk empfangen?)
  handleWakeReason(resetInfo);

  if (runStartupCarousel) {
    // Only on heater start via Funk wake: two carousel rounds
    Serial.println("Starte Seiten-Karussell...");
    display.turnOn();
    display.zeigeSeitenKarussell(state, 2);
    display.zeigeHeizFeedback(state, 3);
  }

  if (faultAction != FAULT_NONE) {
    // Bewusst KEIN while(true) mehr: Das Gerät bleibt bedienbar und die
    // Batterieüberwachung läuft weiter (siehe serviceFault()).
    Serial.println("! Fehler beim Start - Wiederholung im Hintergrund");
    faultRetryDueMs = millis() + FAULT_RETRY_INTERVAL_MS;
  }

  // Kontinuierlicher Betrieb: loop() uebernimmt den zyklischen Ablauf.
  if (data.isHeatingActive()) {
    nextHeartbeatDueTick = data.getCurrentTime() + HEATER_HEARTBEAT_INTERVAL_S;
  } else {
    nextHeartbeatDueTick = 0;
  }
  data.save();
  nextCycleDueMs = millis();
  nextDisplayFrameDueMs = millis();
  Serial.println("Setup beendet, starte Dauerbetrieb in loop().");
}

void loop() {
  handleSerialCommands();
  handleButton();

  if (faultAction != FAULT_NONE) {
    serviceFault();
    delay(10);
    return;
  }

  uint32_t nowMs = millis();
  state.aktuelleZeit = data.getCurrentTime();

  espNow.updateStatusSnapshot(state, data.isHeatingActive(), state.restzeit, state.aktuelleZeit);
  espNow.loop(state.aktuelleZeit);
  // Millis-Basis (Review 04.08.2026): vorher logische Zeit -> Link „tot"
  // bei startTick>0.
  display.setEspNowLinkAlive(espNow.isLinkAlive(millis(), 20000));

  EspNowCommandType pendingCmd = ESPNOW_CMD_NONE;
  if (espNow.popPendingCommand(pendingCmd)) {
    handleEspNowCommand(pendingCmd);
  }

  // Keep the heating countdown and icon animation responsive between full cycles.
  if (data.isHeatingActive() && (int32_t)(nowMs - nextDisplayFrameDueMs) >= 0) {
    state.aktuelleZeit = data.getCurrentTime();
    state.restzeit = data.getRemainingHeatingTime(state.aktuelleZeit);
    if (state.restzeit > 0) {
      display.turnOn();
      display.showHeatingTimeFrame(state);
      data.updateLastDisplayTime(state.aktuelleZeit);
      data.setDisplayActive(true);
    }
    nextDisplayFrameDueMs = nowMs + 120;
  }

  if ((int32_t)(nowMs - nextCycleDueMs) < 0) {
    delay(10);
    return;
  }

  // Entspricht dem frueheren Wake-Intervall (aktiv/inaktiv).
  uint16_t cycleSeconds = power.calculateSleepTime(data.isHeatingActive());
  handleTimerWake();

  if (data.isHeatingActive()) {
    uint32_t nowTick = data.getCurrentTime();
    if (nextHeartbeatDueTick == 0) {
      nextHeartbeatDueTick = nowTick + HEATER_HEARTBEAT_INTERVAL_S;
    }

    if ((int32_t)(nowTick - nextHeartbeatDueTick) >= 0) {
      // WICHTIG (Review 04.08.2026): bei laufender Heizung KEINEN
      // STOP-Ping senden (früher schaltete der Heartbeat die Heizung ab).
      // Statt isHeaterReady(true) (lieferte immer true) wird über den
      // INA226 geprüft, ob überhaupt Heizleistung fließt (Review 08.12.2026).
      bool heartbeatOk = checkHeaterPowerPlausible();

      if (!heartbeatOk) {
        char ts[24];
        formatTimestamp(nowTick, ts, sizeof(ts));
        logger.appendErrorLog(ts, LogManager::ERR_HEATER_NO_POWER,
                              "Keine Heizleistung",
                              state.batterieSpannung, state.innenTemperatur);
        heaterPowerMisses = 0;   // nächste Serie neu bewerten
      }

      #if ENABLE_SERIAL_DEBUG
      if (heartbeatOk) {
        Serial.printf(">> Heartbeat: Heizung zieht Strom (t=%lu s, %.1f W)\n",
                      (unsigned long)nowTick, state.batterieLeistung);
      } else {
        Serial.printf("! Heartbeat: keine Heizleistung (t=%lu s, %.1f W)\n",
                      (unsigned long)nowTick, state.batterieLeistung);
      }
      #endif

      nextHeartbeatDueTick += HEATER_HEARTBEAT_INTERVAL_S;
      if ((int32_t)(nowTick - nextHeartbeatDueTick) >= 0) {
        nextHeartbeatDueTick = nowTick + HEATER_HEARTBEAT_INTERVAL_S;
      }
    }
  } else {
    nextHeartbeatDueTick = 0;
  }

  data.updateEnergy(power.getEnergyConsumption());
  data.updateLastTemp(state.innenTemperatur);
  data.setNextSleepDuration(cycleSeconds);
  data.save();

  nextCycleDueMs = nowMs + ((uint32_t)cycleSeconds * 1000UL);
}

// ============================================================
// WAKE REASON HANDLING
// ============================================================
void handleWakeReason(rst_info* resetInfo) {
  // v6: Der 433-MHz-Wake existiert nicht mehr. Früher löste
  // REASON_EXT_SYS_RST (Optokoppler zog RST low) einen Heizungs-Toggle
  // aus – am HW-364A-Board erzeugt aber auch JEDER RST-Tastendruck diesen
  // Reason. WICHTIG: Alle Reset-Gründe wie normalen Timer-Wake behandeln,
  // sonst schaltet ein RST-Druck die laufende Heizung um.
  (void)resetInfo;
  handleTimerWake();
}

void handleEspNowCommand(EspNowCommandType cmd) {
  switch (cmd) {
    case ESPNOW_CMD_START_HEATER:
      if (!data.isHeatingActive()) {
        startHeatingFromRemote("ESP-NOW");
      }
      break;
    case ESPNOW_CMD_STOP_HEATER:
      if (data.isHeatingActive()) {
        stopHeatingFromRemote("ESP-NOW");
      }
      break;
    case ESPNOW_CMD_REQUEST_STATUS:
      espNow.requestImmediateStatus();
      break;
    case ESPNOW_CMD_NONE:
    default:
      break;
  }
}

// Taster am Cockpit (v6): kurz = Toggle, lang >= BUTTON_LONG_PRESS_MS = STOP.
// Entprellung wie beim Remote (Review 08.12.2026): ohne Filter zählt ein
// Preller beim Loslassen als zweite Flanke und löst einen Kurzdruck aus.
// Guard wie im ESP-NOW-Pfad: START nur wenn aus, STOP nur wenn an.
void handleButton() {
  static bool rawDown = false;
  static uint32_t rawChangeMs = 0;
  static bool wasDown = false;
  static uint32_t downSinceMs = 0;

  uint32_t nowMs = millis();
  bool nowDown = (digitalRead(BUTTON_PIN) == LOW);

  if (nowDown != rawDown) {
    rawDown = nowDown;
    rawChangeMs = nowMs;
    return;
  }
  if ((uint32_t)(nowMs - rawChangeMs) < BUTTON_DEBOUNCE_MS) {
    return;
  }

  if (nowDown && !wasDown) {
    downSinceMs = nowMs;
  }

  if (!nowDown && wasDown) {
    uint32_t pressedMs = nowMs - downSinceMs;
    if (pressedMs >= BUTTON_LONG_PRESS_MS) {
      if (data.isHeatingActive()) {
        stopHeatingFromRemote("Taster lang");
      }
    } else {
      if (data.isHeatingActive()) {
        stopHeatingFromRemote("Taster");
      } else {
        startHeatingFromRemote("Taster");
      }
    }
  }

  wasDown = nowDown;
}

// Sendet START und pflegt den Zustand nur bei Erfolg. true = Heizung läuft.
bool commandStartHeater() {
  digitalWrite(LED_YELLOW, HIGH);  // Yellow ON – W-Bus active
  wbus.begin();
  bool ready = wbus.isHeaterReady();
  bool started = ready && wbus.startHeater();
  wbus.end();
  digitalWrite(LED_YELLOW, LOW);   // Yellow OFF – W-Bus done

  if (!started) {
    return false;
  }

  data.setHeatingActive(true, data.getCurrentTime());
  data.updateLastLogTime(data.getCurrentTime());
  data.setDisplayActive(true);
  data.setDisplayPage(PAGE_STATUS);
  power.startHeating();
  state.aktuelleZeit = data.getCurrentTime();
  state.restzeit = HEATING_DURATION_S;
  heaterPowerMisses = 0;
  return true;
}

// Sendet STOP und pflegt den Zustand nur bei Erfolg. true = Heizung ist aus.
bool commandStopHeater() {
  digitalWrite(LED_YELLOW, HIGH);  // Yellow ON – W-Bus active
  wbus.begin();
  bool stopped = wbus.stopHeater();
  wbus.end();
  digitalWrite(LED_YELLOW, LOW);   // Yellow OFF – W-Bus done

  if (!stopped) {
    return false;
  }

  data.setHeatingActive(false, 0);
  data.setDisplayActive(false);
  data.setDisplayPage(PAGE_STATUS);
  power.stopHeating();
  state.restzeit = 0;
  heaterPowerMisses = 0;
  return true;
}

void startHeatingFromRemote(const char* triggerLine1) {
  display.showMessage(triggerLine1, "Pruefe Heizung");

  if (!commandStartHeater()) {
    // Früher: latchedError = true -> Gerät stand bis zum Stromausfall still.
    enterFault(FAULT_START, triggerLine1);
    return;
  }

  runStartupCarousel = true;
  data.updateLastDisplayTime(0);
  sensors.readAll(state, true);
  display.turnOn();
  display.setCurrentPage(data.getDisplayPage());
  display.update(state);
  data.setDisplayPage(display.getCurrentPage());
  data.updateLastDisplayTime(state.aktuelleZeit);
  espNow.requestImmediateStatus();
}

void stopHeatingFromRemote(const char* triggerLine1) {
  display.showMessage(triggerLine1, "Stoppe Heizung");

  if (!commandStopHeater()) {
    enterFault(FAULT_STOP, triggerLine1);
    return;
  }

  display.showHeaterOffFeedback();
  espNow.requestImmediateStatus();
}

// ============================================================
// FAULT HANDLING (nicht blockierend, Review 08.12.2026)
// ============================================================
void enterFault(FaultAction action, const char* trigger) {
  faultAction = action;
  faultTrigger = trigger ? trigger : "";
  faultRetryDueMs = millis() + FAULT_RETRY_INTERVAL_MS;

  char ts[24];
  formatTimestamp(data.getCurrentTime(), ts, sizeof(ts));
  if (action == FAULT_STOP) {
    logger.appendErrorLog(ts, LogManager::ERR_STOP_FAILED,
                          "Stop fehlgeschlagen",
                          state.batterieSpannung, state.innenTemperatur);
  } else {
    logger.appendErrorLog(ts, LogManager::ERR_HEATER_OFFLINE,
                          "Start fehlgeschlagen",
                          state.batterieSpannung, state.innenTemperatur);
  }

  data.setDisplayActive(true);
  display.turnOn();
  display.showPersistentStatus(action == FAULT_STOP ? "Stop fehlgeschl."
                                                    : "Start fehlgeschl.",
                               "Wiederholung...");

  #if ENABLE_SERIAL_DEBUG
  Serial.printf("! FAULT %s (Ausloeser: %s) - Wiederholung alle %u s\n",
                action == FAULT_STOP ? "STOP" : "START",
                faultTrigger,
                (unsigned)(FAULT_RETRY_INTERVAL_MS / 1000));
  #endif
}

void clearFault(const char* reason) {
  #if ENABLE_SERIAL_DEBUG
  Serial.printf(">> Fehler behoben: %s\n", reason ? reason : "");
  #endif
  faultAction = FAULT_NONE;
  faultTrigger = "";
  // Nur ausschalten, wenn keine Heizung läuft – sonst würde der gerade
  // erfolgreich gestartete Zyklus sofort wieder dunkel.
  if (!data.isHeatingActive()) {
    data.setDisplayActive(false);
  }
  data.setDisplayPage(PAGE_STATUS);
}

// Läuft statt des früheren "delay(250); return;" – Sensoren, Fernbedienung
// und Anzeige bleiben aktiv, der fehlgeschlagene Befehl wird wiederholt.
void serviceFault() {
  uint32_t nowMs = millis();
  state.aktuelleZeit = data.getCurrentTime();

  // Restzeit weiterführen, damit die Fernbedienung keinen eingefrorenen
  // Countdown anzeigt.
  if (data.isHeatingActive()) {
    state.restzeit = data.getRemainingHeatingTime(state.aktuelleZeit);
  } else {
    state.restzeit = 0;
  }

  sensors.readAll(state);
  espNow.updateStatusSnapshot(state, data.isHeatingActive(), state.restzeit, state.aktuelleZeit);
  espNow.loop(state.aktuelleZeit);
  display.setEspNowLinkAlive(espNow.isLinkAlive(millis(), 20000));

  EspNowCommandType pendingCmd = ESPNOW_CMD_NONE;
  if (espNow.popPendingCommand(pendingCmd)) {
    if (pendingCmd == ESPNOW_CMD_STOP_HEATER) {
      if (faultAction == FAULT_START) {
        clearFault("STOP von Fernbedienung");   // Startversuch verwerfen
      } else {
        faultRetryDueMs = nowMs;                // STOP sofort versuchen
      }
    } else if (pendingCmd == ESPNOW_CMD_START_HEATER && faultAction == FAULT_START) {
      faultRetryDueMs = nowMs;                  // erneuter Startversuch sofort
    }
  }

  if ((int32_t)(nowMs - faultRetryDueMs) < 0) {
    return;
  }
  faultRetryDueMs = nowMs + FAULT_RETRY_INTERVAL_MS;

  if (faultAction == FAULT_STOP) {
    if (commandStopHeater()) {
      display.showHeaterOffFeedback();
      espNow.requestImmediateStatus();
      clearFault("Stop erfolgreich");
    }
  } else if (faultAction == FAULT_START) {
    if (commandStartHeater()) {
      sensors.readAll(state, true);
      display.turnOn();
      display.setCurrentPage(data.getDisplayPage());
      display.update(state);
      data.setDisplayPage(display.getCurrentPage());
      espNow.requestImmediateStatus();
      clearFault("Start erfolgreich");
    }
  }
}

// isHeaterReady(true) meldete bisher immer "true" – die laufende Heizung
// lässt sich per W-Bus nicht abfragen, ohne sie zu stören. Ersatz:
// Plausibilisierung über den INA226 (es muss Leistung fließen).
// Betrag, weil die Stromrichtung je nach Verkabelung negativ sein kann.
bool checkHeaterPowerPlausible() {
  if (state.ina226Status != SENSOR_OK) {
    return true;                    // keine Messung -> keine Aussage
  }
  if (fabs(state.batterieLeistung) >= HEATER_MIN_POWER_W) {
    heaterPowerMisses = 0;
    return true;
  }
  if (heaterPowerMisses < 255) {
    heaterPowerMisses++;
  }
  return (heaterPowerMisses < HEATER_POWER_CHECK_MISSES);
}

void handleTimerWake() {
  state.aktuelleZeit = data.getCurrentTime();

  if (data.isHeatingActive()) {
    state.restzeit = data.getRemainingHeatingTime(state.aktuelleZeit);
  } else {
    state.restzeit = 0;
  }
  
  // Read all sensors
  sensors.readAll(state);
  
  // Check battery health – nur bei gültiger INA226-Messung (Review
  // 04.08.2026): bei I2C-Fehler stand 0 V da und erzwang einen Stopp.
  bool shouldStopHeating = false;
  if (state.ina226Status == SENSOR_OK) {
    power.checkBatteryHealth(state.batterieSpannung, shouldStopHeating);
  }
  
  if (data.isHeatingActive()) {
    processHeatingStatus(shouldStopHeating);
  }
}

void processHeatingStatus(bool forcedStop) {
  uint32_t elapsedTime = data.getHeatingElapsedTime(state.aktuelleZeit);
  
  if (forcedStop || elapsedTime >= HEATING_DURATION_S) {
    // Stop heater
    if (forcedStop) {
      char ts[24];
      formatTimestamp(state.aktuelleZeit, ts, sizeof(ts));
      logger.appendErrorLog(ts, LogManager::ERR_BATTERY_LOW,
                            "Zwangsstopp Batterie",
                            state.batterieSpannung, state.innenTemperatur);
    }
    // Schlägt der STOP fehl, bleibt der Zustand "Heizung läuft": sonst
    // betrachtet die Firmware eine weiterlaufende Heizung als aus – ohne
    // Timer, ohne Batterieüberwachung, ohne weitere Logs.
    if (commandStopHeater()) {
      display.showHeaterOffFeedback();
      data.setDisplayPage(PAGE_STATUS);
    } else {
      enterFault(FAULT_STOP, forcedStop ? "Batterie-Zwangsstopp"
                                        : "Heizdauer abgelaufen");
    }
  } else {
    // Still heating
    state.restzeit = HEATING_DURATION_S - elapsedTime;
    
    // Update energy tracking
    power.updateEnergy(state.batterieLeistung, state.aktuelleZeit);

    // Write one runtime log entry every ENERGY_LOG_INTERVAL_S seconds.
    uint32_t lastLogTime = data.getLastLogTime();
    if ((state.aktuelleZeit - lastLogTime) >= ENERGY_LOG_INTERVAL_S) {
      char ts[24];
      formatTimestamp(state.aktuelleZeit, ts, sizeof(ts));

      #if ENABLE_SERIAL_DEBUG
      Serial.printf("LOG,ts=%s,t=%lu,rest=%lu,temp=%.1f,batt=%.2fV,p=%.1fW\n",
                    ts,
                    (unsigned long)state.aktuelleZeit,
                    (unsigned long)state.restzeit,
                    state.innenTemperatur,
                    state.batterieSpannung,
                    state.batterieLeistung);
      #endif

      if (!logger.appendRuntimeLog(state.aktuelleZeit, ts, state, true, state.restzeit)) {
        #if ENABLE_SERIAL_DEBUG
        Serial.println("! Failed writing /logs/runtime.csv");
        #endif
      }

      data.updateLastLogTime(state.aktuelleZeit);
    }
    
    // Update display if needed
    uint32_t timeSinceLastUpdate = state.aktuelleZeit - data.getLastDisplayTime();
    if (timeSinceLastUpdate >= ACTIVE_SLEEP_S || !data.shouldKeepDisplayOn()) {
      display.turnOn();
      display.showHeatingTimeOnly(state);
      data.updateLastDisplayTime(state.aktuelleZeit);
      data.setDisplayActive(true);
    }
  }
}

// ============================================================
// SLEEP MANAGEMENT
// ============================================================
void goToSleep() {
  uint16_t sleepSeconds = power.calculateSleepTime(data.isHeatingActive());

  // Update data before sleep
  data.updateEnergy(power.getEnergyConsumption());
  data.updateLastTemp(state.innenTemperatur);
  data.setNextSleepDuration(sleepSeconds);
  data.save();
  
  // Turn off all peripherals
  if (!data.isHeatingActive()) {
    display.turnOff();
  }
  wbus.end();

  // Turn off LEDs to minimise current draw during deep sleep
  digitalWrite(LED_GREEN,  LOW);
  digitalWrite(LED_YELLOW, LOW);
  
  Serial.flush();
  
  #if ENABLE_SERIAL_DEBUG
  Serial.printf(">> Deep sleep deaktiviert, waere %u Sekunden\n", sleepSeconds);
  #endif

  // Deep sleep absichtlich deaktiviert, da der ESP sich aufhaengt.
  // delay(1000);
  // uint64_t sleepTimeUs = (uint64_t)sleepSeconds * 1000000ULL;
  // ESP.deepSleep(sleepTimeUs);
}

// ============================================================
// UTILITY FUNCTIONS
// ============================================================
void printDebugInfo() {
  #if ENABLE_SERIAL_DEBUG
  Serial.println("\n=== DEBUG INFO ===");
  Serial.printf("Temperature: %.1f°C\n", state.innenTemperatur);
  Serial.printf("Humidity: %.0f%%\n", state.innenLuftfeuchtigkeit);
  Serial.printf("Pressure: %.0f hPa\n", state.luftdruck);
  Serial.printf("Battery: %.2fV | %.1fmA | %.1fmW\n", 
                state.batterieSpannung, state.batterieStrom * 1000, state.batterieLeistung * 1000);
  Serial.printf("Heating: %s (%u s remaining)\n", 
                data.isHeatingActive() ? "YES" : "NO", state.restzeit);
  Serial.printf("Energy: %.1f Wh\n", power.getEnergyConsumption());
  Serial.println("==================\n");
  #endif
}

void formatTimestamp(uint32_t logicalTime, char* out, size_t outSize) {
  uint32_t unixTime = 0;
  if (!data.getUnixTime(logicalTime, unixTime)) {
    snprintf(out, outSize, "UNSYNC");
    return;
  }

  time_t t = (time_t)unixTime;
  struct tm tmVal;
  gmtime_r(&t, &tmVal);
  snprintf(out, outSize, "%02d.%02d.%04d_%02d:%02d:%02d",
           tmVal.tm_mday,
           tmVal.tm_mon + 1,
           tmVal.tm_year + 1900,
           tmVal.tm_hour,
           tmVal.tm_min,
           tmVal.tm_sec);
}

void handleSerialTimeSync() {
  // Optional: set time from monitor with "SETUNIX=1743240000"
  // Wait briefly on boot so user can send command.
  const uint32_t waitMs = 1200;
  uint32_t start = millis();

  while (millis() - start < waitMs) {
    if (!Serial.available()) {
      delay(10);
      continue;
    }

    String line = Serial.readStringUntil('\n');
    line.trim();

    if (line.startsWith("SETUNIX=")) {
      uint32_t unixVal = (uint32_t)line.substring(8).toInt();
      if (unixVal > 1000000000UL) {
        uint32_t nowTick = data.getCurrentTime();
        data.setUnixTime(unixVal, nowTick);
        data.save();
        Serial.printf("TIME OK: unix=%lu\n", (unsigned long)unixVal);
      } else {
        Serial.println("TIME ERR: invalid unix");
      }
      break;
    }

    if (line == "TIME?") {
      char ts[24];
      formatTimestamp(data.getCurrentTime(), ts, sizeof(ts));
      Serial.printf("TIME=%s\n", ts);
      break;
    }
  }
}

// Nicht blockierende Serienkonsole im Betrieb (Review 08.12.2026):
//   DEBUG?      – Messwerte ausgeben (macht printDebugInfo() nutzbar)
//   STATUS?     – kompakte Zustandszeile inkl. Fehlerzustand
//   TIME?       – logische Zeit als Datum/Uhrzeit
//   SETUNIX=<n> – Unix-Zeit setzen
void handleSerialCommands() {
  if (!Serial.available()) {
    return;
  }

  String line = Serial.readStringUntil('\n');
  line.trim();
  if (line.length() == 0) {
    return;
  }

  if (line == "DEBUG?") {
    printDebugInfo();
    return;
  }

  if (line == "STATUS?") {
    char ts[24];
    formatTimestamp(data.getCurrentTime(), ts, sizeof(ts));
    Serial.printf("STATUS t=%lu (%s) heizung=%u rest=%lu fault=%u power=%.1fW link=%u\n",
                  (unsigned long)data.getCurrentTime(),
                  ts,
                  data.isHeatingActive() ? 1U : 0U,
                  (unsigned long)state.restzeit,
                  (unsigned)faultAction,
                  state.batterieLeistung,
                  espNow.isLinkAlive(millis(), 20000) ? 1U : 0U);
    return;
  }

  if (line == "TIME?") {
    char ts[24];
    formatTimestamp(data.getCurrentTime(), ts, sizeof(ts));
    Serial.printf("TIME=%s\n", ts);
    return;
  }

  if (line.startsWith("SETUNIX=")) {
    uint32_t unixVal = (uint32_t)line.substring(8).toInt();
    if (unixVal > 1000000000UL) {
      data.setUnixTime(unixVal, data.getCurrentTime());
      data.save();
      Serial.printf("TIME OK: unix=%lu\n", (unsigned long)unixVal);
    } else {
      Serial.println("TIME ERR: invalid unix");
    }
  }
}
