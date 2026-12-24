#define LOG_MODULE "TEMP"

#include "TemperatureSensors.h"
#include "Logger.h"
#include "Config.h"
#include "StateManager.h"
#include <OneWire.h>
#include <DallasTemperature.h>

#if ENABLE_TEMPERATURE_SENSORS
// OneWire instances for each sensor
OneWire inletWire(TEMP_INLET_PIN);
OneWire heaterWire(TEMP_HEATER_PIN);
OneWire ambientWire(TEMP_AMBIENT_PIN);

// DallasTemperature instances
DallasTemperature inletSensor(&inletWire);
DallasTemperature heaterSensor(&heaterWire);
DallasTemperature ambientSensor(&ambientWire);
#endif

// ============================================
// INITIALIZATION
// ============================================

void initTemperatureSensors() {
#if ENABLE_TEMPERATURE_SENSORS
  LOG_INFO("Initializing temperature sensors...");

  inletSensor.begin();
  heaterSensor.begin();
  ambientSensor.begin();

#ifndef NO_HARDWARE
  LOG_INFOF("Inlet sensor devices on GPIO %d: %d", TEMP_INLET_PIN, inletSensor.getDeviceCount());
  LOG_INFOF("Heater sensor devices on GPIO %d: %d", TEMP_HEATER_PIN, heaterSensor.getDeviceCount());
  LOG_INFOF("Ambient sensor devices on GPIO %d: %d", TEMP_AMBIENT_PIN, ambientSensor.getDeviceCount());
#endif

  // Set resolution to 12-bit (0.0625°C precision)
  inletSensor.setResolution(12);
  heaterSensor.setResolution(12);
  ambientSensor.setResolution(12);

  LOG_INFO("Temperature sensors initialized");
#else
  LOG_WARN("Temperature sensors DISABLED (ENABLE_TEMPERATURE_SENSORS not defined)");
#endif
}

// ============================================
// SENSOR FAILSAFE
// ============================================

#if ENABLE_TEMPERATURE_SENSORS
static const char* const REASON_INLET_FAILURE = "INLET_SENSOR_FAILURE";
static const char* const REASON_BOTH_FAILED = "CRITICAL_SENSOR_FAILURE";

// Enter failsafe after SENSOR_FAILURE_READS bad inlet readings, and leave it after
// SENSOR_RECOVERY_READS good ones in a row. Bad readings are only forgotten after
// that same good run, so a sensor flickering between good and bad still trips it.
// Only failsafes raised here are cleared here - never an overheat.
static void updateSensorFailsafe(bool inletValid, bool heaterValid) {
  static uint8_t badReads = 0;
  static uint8_t goodStreak = 0;

  StateManager& stateMgr = StateManager::getInstance();
  bool inFailsafe = stateMgr.isInFailsafeMode();
  bool bothFailed = inFailsafe && strcmp(stateMgr.getFailsafeReason(), REASON_BOTH_FAILED) == 0;
  bool inletFailed = inFailsafe && strcmp(stateMgr.getFailsafeReason(), REASON_INLET_FAILURE) == 0;

  if (!inletValid) {
    goodStreak = 0;
    if (badReads < SENSOR_FAILURE_READS) {
      badReads++;
#ifndef NO_HARDWARE
      LOG_WARNF("Bad inlet reading %d of %d before failsafe", badReads, SENSOR_FAILURE_READS);
#endif
    }
#ifndef NO_HARDWARE
    if (badReads >= SENSOR_FAILURE_READS && !inFailsafe) {
      enterFailsafeMode(heaterValid ? REASON_INLET_FAILURE : REASON_BOTH_FAILED);
    }
#endif
    return;
  }

  // If both sensors had failed, both must be back before the readings count as good
  if (bothFailed && !heaterValid) {
    goodStreak = 0;
    return;
  }

  if (goodStreak < SENSOR_RECOVERY_READS) {
    goodStreak++;
  }
  if (goodStreak >= SENSOR_RECOVERY_READS) {
    badReads = 0;
    if (inletFailed || bothFailed) {
      clearFailsafeMode();
      LOG_WARN("Sensors recovered - heater stays OFF until re-enabled");
    }
  }
}
#endif

// ============================================
// TEMPERATURE READING
// ============================================

#if ENABLE_TEMPERATURE_SENSORS
// The library only searches a pin inside begin(). A pin with no sensor at boot would
// otherwise read as disconnected until the next restart, even after one is connected.
static void rescanIfMissing(DallasTemperature& sensor, const char* name, int pin) {
  if (sensor.getDeviceCount() > 0) {
    return;
  }
  sensor.begin();
  if (sensor.getDeviceCount() > 0) {
    sensor.setResolution(12);
    LOG_INFOF("%s sensor found on GPIO %d", name, pin);
  }
}
#endif

void readTemperatures() {
#if ENABLE_TEMPERATURE_SENSORS
  rescanIfMissing(inletSensor, "Inlet", TEMP_INLET_PIN);
  rescanIfMissing(heaterSensor, "Heater", TEMP_HEATER_PIN);
  rescanIfMissing(ambientSensor, "Ambient", TEMP_AMBIENT_PIN);

  // Request temperatures from all sensors (no mutex needed - hardware access)
  inletSensor.requestTemperatures();
  heaterSensor.requestTemperatures();
  ambientSensor.requestTemperatures();

  // Read and convert temperatures to local variables
  float inletTemp = 0.0, heaterTemp = 0.0, ambientTemp = 0.0;
  bool inletValid = false, heaterValid = false, ambientValid = false;

  // Read inlet temperature
  float inletC = inletSensor.getTempCByIndex(0);
  if (inletC != DEVICE_DISCONNECTED_C) {
    inletTemp = celsiusToFahrenheit(inletC);
    inletValid = isValidTemperature(inletTemp);

#ifndef NO_HARDWARE
    if (!inletValid) {
      LOG_WARNF("Inlet temp out of range: %.1f", inletTemp);
    }
  } else {
    LOG_WARN("Inlet sensor disconnected");
#endif
  }

  // Read heater temperature
  float heaterC = heaterSensor.getTempCByIndex(0);
  if (heaterC != DEVICE_DISCONNECTED_C) {
    heaterTemp = celsiusToFahrenheit(heaterC);
    heaterValid = isValidHeaterReading(heaterC);

#ifndef NO_HARDWARE
    if (!heaterValid) {
      LOG_WARNF("Heater temp out of range: %.1f", heaterTemp);
    }
  } else {
    LOG_WARN("Heater sensor disconnected");
#endif
  }

  // Read ambient temperature (3rd sensor)
  float ambientC = ambientSensor.getTempCByIndex(0);
  if (ambientC != DEVICE_DISCONNECTED_C) {
    ambientTemp = celsiusToFahrenheit(ambientC);
    ambientValid = isValidTemperature(ambientTemp);

#ifndef NO_HARDWARE
    if (!ambientValid) {
      LOG_WARNF("Ambient temp out of range: %.1f", ambientTemp);
    }
  } else {
    LOG_WARN("Ambient sensor disconnected");
#endif
  }

  // Update state first. An invalid inlet reading turns the heater off on the
  // next control cycle, without waiting for failsafe.
  StateManager& stateMgr = StateManager::getInstance();
  stateMgr.setInletTemp(inletTemp);
  stateMgr.setInletTempValid(inletValid);
  stateMgr.setHeaterTemp(heaterTemp);
  stateMgr.setHeaterTempValid(heaterValid);
  stateMgr.setAmbientTemp(ambientTemp);
  stateMgr.setAmbientTempValid(ambientValid);

  updateSensorFailsafe(inletValid, heaterValid);

  // Log valid temperatures (using local copies)
  // Build a single formatted string for all valid temperatures
#ifndef NO_HARDWARE
  char tempMsg[80] = "";
  bool hasData = false;

  if (inletValid) {
    sprintf(tempMsg + strlen(tempMsg), "Inlet: %.1f°F  ", inletTemp);
    hasData = true;
  }

  if (heaterValid) {
    sprintf(tempMsg + strlen(tempMsg), "Heater: %.1f°F  ", heaterTemp);
    hasData = true;
  }

  if (ambientValid) {
    sprintf(tempMsg + strlen(tempMsg), "Ambient: %.1f°F", ambientTemp);
    hasData = true;
  }

  if (hasData) {
    log(LOG_INFO, LOG_MODULE, tempMsg, false);  // Every 5s: serial only, not flash
  }
#endif
#else
  // Temperature sensors disabled - do nothing
#endif
}

// ============================================
// HELPER FUNCTIONS
// ============================================

float celsiusToFahrenheit(float celsius) {
  return (celsius * 9.0 / 5.0) + 32.0;
}

bool isValidTemperature(float temp) {
  return (temp >= INVALID_TEMP_LOW && temp <= INVALID_TEMP_HIGH);
}

bool isValidHeaterReading(float tempC) {
  float temp = celsiusToFahrenheit(tempC);
  return tempC != DS18B20_POWER_ON_TEMP_C && temp >= INVALID_TEMP_LOW && temp <= HEATER_SENSOR_MAX_TEMP;
}
