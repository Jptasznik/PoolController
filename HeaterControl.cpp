#define LOG_MODULE "HEATER"

#include "HeaterControl.h"
#include "Logger.h"
#include "Config.h"
#include "StateManager.h"
#include "SettingsManager.h"
#include "PumpControl.h"

// ============================================
// INITIALIZATION
// ============================================

void initHeaterControl() {
#if ENABLE_HEATER
  LOG_INFO("Initializing heater control...");

  pinMode(HEATER_PIN, OUTPUT);
  digitalWrite(HEATER_PIN, LOW);

  LOG_INFO("Heater control initialized");
#else
  LOG_WARN("Heater control DISABLED (ENABLE_HEATER not defined)");
#endif
}

// ============================================
// CONTROL SYSTEM LOGIC
// ============================================

// Short-cycle protection: set when the heater turns off, for any reason.
// Not kept across reboots.
static bool restartDelayActive = false;
static unsigned long heaterOffTime = 0;

void runControlSystem() {
  // CRITICAL SAFETY: Check for overheat condition FIRST
  checkEmergencyOverheat();

  // Check if heater should be on (this function handles mutex internally)
  bool shouldBeOn = shouldHeaterBeOn();

  // Get current state using StateManager API
  StateManager& stateMgr = StateManager::getInstance();

  HeaterStatus previousStatus = stateMgr.getHeaterStatus();
  bool heaterEnabled = stateMgr.isHeaterEnabled();
  PumpState currentPumpState = stateMgr.getPumpState();
  bool inCooldown = stateMgr.isInCooldown();
  float inletTemp = stateMgr.getInletTemp();
  float targetTemp = stateMgr.getTargetTemp();

  // Determine new status
  HeaterStatus newStatus;
  if (shouldBeOn) {
    newStatus = HEATER_ON;
  } else {
    newStatus = heaterEnabled ? HEATER_ENABLED : HEATER_OFF;
  }

  // Update heater status
  stateMgr.setHeaterStatus(newStatus);

  // Start the restart delay when the heater goes off. Tracked separately from
  // previousStatus, which failsafe and emergency shutdown reset on their own.
  static bool heaterWasOn = false;
  if (heaterWasOn && newStatus != HEATER_ON) {
    restartDelayActive = true;
    heaterOffTime = millis();
  }
  heaterWasOn = (newStatus == HEATER_ON);

  // CRITICAL SAFETY: Ensure pump runs when heater is on
  if (newStatus == HEATER_ON && currentPumpState == PUMP_OFF) {
    LOG_WARN("SAFETY: Starting pump (LOW) because heater is ON");
    setPumpState(PUMP_LOW);  // This function handles mutex internally
  }

  // Apply heater state to hardware
  applyHeaterState();

  // Handle transitions
  if (previousStatus == HEATER_ON && newStatus != HEATER_ON) {
    LOG_INFO("Heater turned OFF - starting cooldown");
    startCooldown();
  }

  // Check cooldown completion
  if (inCooldown && isCooldownComplete()) {
    endCooldown();
  }

  // Log state changes
#ifndef NO_HARDWARE
  if (previousStatus != newStatus) {
    LOG_INFOF("Heater status changed: %s (Inlet: %.1f°F, Target: %.1f°F)",
              getHeaterStatusString(), inletTemp, targetTemp);
  }
#endif
}

// ============================================
// HEATER STATE APPLICATION
// ============================================

void applyHeaterState() {
#if ENABLE_HEATER
  StateManager& stateMgr = StateManager::getInstance();
  HeaterStatus currentStatus = stateMgr.getHeaterStatus();

  if (currentStatus == HEATER_ON) {
    digitalWrite(HEATER_PIN, HIGH);
  } else {
    digitalWrite(HEATER_PIN, LOW);
  }
#else
  // Heater disabled - do nothing
#endif
}

// ============================================
// HEATER DECISION LOGIC
// ============================================

// The control cycle runs every second and WARN logs are written to flash,
// so log why the heater is blocked only when the reason changes.
static volatile HeaterBlockReason lastBlockReason = BLOCK_NONE;  // Also read by the LCD task

HeaterBlockReason getHeaterBlockReason() {
  return lastBlockReason;
}

static bool isNewBlockReason(HeaterBlockReason reason) {
  bool changed = (reason != lastBlockReason);
  lastBlockReason = reason;
  return changed;
}

bool shouldHeaterBeOn() {
  // Read all state values using StateManager API
  StateManager& stateMgr = StateManager::getInstance();

  bool heaterEnabled = stateMgr.isHeaterEnabled();
  bool emergencyShutdown = stateMgr.isEmergencyShutdown();
  bool inletTempValid = stateMgr.isInletTempValid();
  bool heaterTempValid = stateMgr.isHeaterTempValid();
  float inletTemp = stateMgr.getInletTemp();
  float heaterTemp = stateMgr.getHeaterTemp();
  float minHeaterTemp = stateMgr.getMinHeaterTemp();
  float maxHeaterTemp = stateMgr.getMaxHeaterTemp();
  float targetTemp = stateMgr.getTargetTemp();
  bool quietOverride = stateMgr.updateQuietOverride();  // Before any return, so switching off ends it

  // Heater turns ON when ALL conditions met:
  // 1. Heater enabled by user
  if (!heaterEnabled) {
    lastBlockReason = BLOCK_NONE;
    return false;
  }

  // 2. Emergency shutdown not active
  if (emergencyShutdown) {
    return false;
  }

  // 3. SAFETY: Check heater outlet temperature for overheat
  if (heaterTempValid && heaterTemp > MAX_HEATER_TEMP) {
    LOG_ERROR("!!! HEATER OVERHEAT DETECTED !!!");
#ifndef NO_HARDWARE
    LOG_ERRORF("Heater temperature: %.1f°F", heaterTemp);
#endif
    triggerEmergencyShutdown();
    return false;
  }

  // 4. Within operating hours, unless overridden by holding the heater button
  if (!quietOverride && !isWithinOperatingHours()) {
    if (!isClockSet()) {
      if (isNewBlockReason(BLOCK_NO_CLOCK)) LOG_WARN("Heater OFF: Clock not set (no WiFi), can't check operating hours");
    } else {
      if (isNewBlockReason(BLOCK_QUIET_HOURS)) LOG_INFO("Heater OFF: Outside operating hours");
    }
    return false;
  }

  // 5. Valid temperature readings from both sensors
  if (!inletTempValid) {
    if (isNewBlockReason(BLOCK_SENSOR)) LOG_WARN("Heater OFF: Invalid temperature sensor");
    return false;
  }

  // Without the heater sensor the overheat shutoff is blind
  if (!heaterTempValid) {
    if (isNewBlockReason(BLOCK_HEATER_SENSOR)) LOG_WARN("Heater OFF: Heater sensor not reading, no overheat protection");
    return false;
  }

  // 6. Temperature check (hard safety limits)
  if (inletTemp < INVALID_TEMP_LOW || inletTemp > INVALID_TEMP_HIGH) {
    if (isNewBlockReason(BLOCK_RANGE)) LOG_WARN("Heater OFF: Temperature out of safe range");
    return false;
  }

  // 7. User-configurable minimum heater temperature
  if (inletTemp < minHeaterTemp) {
#ifndef NO_HARDWARE
    if (isNewBlockReason(BLOCK_MIN_TEMP)) LOG_WARNF("Heater OFF: Water temp %.1f°F below minimum %.1f°F", inletTemp, minHeaterTemp);
#endif
    return false;
  }

  // 8. User-configurable maximum heater temperature
  if (inletTemp >= maxHeaterTemp) {
#ifndef NO_HARDWARE
    if (isNewBlockReason(BLOCK_MAX_TEMP)) LOG_WARNF("Heater OFF: Water temp %.1f°F at or above maximum %.1f°F", inletTemp, maxHeaterTemp);
#endif
    return false;
  }

  // 9. Runtime limit check
  if (isRuntimeLimitExceeded()) {
    if (isNewBlockReason(BLOCK_RUNTIME)) LOG_WARN("Heater OFF: Daily runtime limit exceeded");
    return false;
  }

  // 10. Inlet temperature < Target temperature
  // Once on, heat all the way to target. Once off, wait for the water to cool
  // by HEATER_HYSTERESIS so sensor noise at the target can't toggle the relay.
  bool heaterIsOn = (stateMgr.getHeaterStatus() == HEATER_ON);
  float turnOnBelow = heaterIsOn ? targetTemp : targetTemp - HEATER_HYSTERESIS;
  if (inletTemp >= turnOnBelow) {
#ifndef NO_HARDWARE
    if (isNewBlockReason(BLOCK_AT_TEMP)) LOG_INFOF("Heater OFF: Water at temperature (%.1f°F, heats again below %.1f°F)", inletTemp, targetTemp - HEATER_HYSTERESIS);
#else
    lastBlockReason = BLOCK_AT_TEMP;
#endif
    return false;
  }

  // 11. Minimum off time since the heater last ran (only delays turning on)
  if (!heaterIsOn && restartDelayActive) {
    if (millis() - heaterOffTime < HEATER_MIN_OFF_TIME) {
      if (isNewBlockReason(BLOCK_MIN_OFF)) LOG_INFO("Heater waiting: minimum off time before restart");
      return false;
    }
    restartDelayActive = false;
  }

  lastBlockReason = BLOCK_NONE;

  // All conditions met - heater should be ON
  return true;
}

// ============================================
// DISPLAY TEXT
// ============================================

void getHeaterDisplayText(char* buffer, size_t size) {
  StateManager& stateMgr = StateManager::getInstance();
  HeaterStatus status = stateMgr.getHeaterStatus();
  const char* text;

  if (stateMgr.isEmergencyShutdown()) {
    text = "E-STOP";
  } else if (stateMgr.isOverheatLockout()) {
    text = "OVERHEAT";
  } else if (stateMgr.isInFailsafeMode()) {
    text = "FAILSAFE";
  } else if (!stateMgr.isHeaterEnabled()) {
    // Switched off by the user. Status can still be ON until the next control cycle.
    text = (stateMgr.isInCooldown() || status == HEATER_ON) ? "COOL DOWN" : "OFF";
  } else if (status == HEATER_ON) {
    text = stateMgr.isQuietOverride() ? "ON (OVR)" : "ON";
  } else {
    // Enabled but not heating: say why
    switch (lastBlockReason) {
      case BLOCK_NO_CLOCK:    text = "NO CLOCK"; break;
      case BLOCK_QUIET_HOURS: text = "QUIET"; break;
      case BLOCK_SENSOR:      text = "NO SENSOR"; break;
      case BLOCK_HEATER_SENSOR: text = "HTR PROBE"; break;
      case BLOCK_RANGE:       text = "BAD TEMP"; break;
      case BLOCK_MIN_TEMP:    text = "TOO COLD"; break;
      case BLOCK_MAX_TEMP:    text = "TOO HOT"; break;
      case BLOCK_RUNTIME:     text = "MAX HOURS"; break;
      case BLOCK_AT_TEMP:     text = "AT TEMP"; break;
      case BLOCK_MIN_OFF: {
        unsigned long elapsed = millis() - heaterOffTime;
        unsigned long left = (elapsed < HEATER_MIN_OFF_TIME) ? (HEATER_MIN_OFF_TIME - elapsed + 999) / 1000 : 0;
        if (left < 600) {
          snprintf(buffer, size, "WAIT %lu:%02lu", left / 60, left % 60);
        } else {
          snprintf(buffer, size, "WAIT %lum", left / 60);
        }
        return;
      }
      default:                text = "CHECKING"; break;
    }
  }
  snprintf(buffer, size, "%s", text);
}

// ============================================
// EMERGENCY OVERHEAT PROTECTION
// ============================================

void checkEmergencyOverheat() {
  // Read critical state using StateManager API
  StateManager& stateMgr = StateManager::getInstance();

  bool heaterTempValid = stateMgr.isHeaterTempValid();
  float heaterTemp = stateMgr.getHeaterTemp();
  bool inFailsafeMode = stateMgr.isInFailsafeMode();
  bool overheatLockout = stateMgr.isOverheatLockout();

  // Only check if we have valid temperature and not already in failsafe/lockout
  if (!heaterTempValid || inFailsafeMode || overheatLockout) {
    return;
  }

  // CRITICAL: Check for overheat condition
  if (heaterTemp > MAX_HEATER_TEMP) {
    LOG_ERROR("!!! EMERGENCY: HEATER OVERHEAT DETECTED !!!");
#ifndef NO_HARDWARE
    LOG_ERRORF("Heater temp: %.1f°F (max: %.1f°F)", heaterTemp, MAX_HEATER_TEMP);
#endif

#ifndef NO_HARDWARE
    // Immediate hardware shutdown (critical safety)
    digitalWrite(HEATER_PIN, LOW);

    // Set overheat lockout state using StateManager API
    StateManager& stateMgr = StateManager::getInstance();
    stateMgr.setOverheatLockout(true);
    stateMgr.setOverheatDetectedTime(millis());

    // Enter failsafe mode
    enterFailsafeMode("HEATER_OVERHEAT");

    // Disable heater in settings (requires manual re-enable)
    saveHeaterEnabled(false);

    LOG_ERROR("OVERHEAT LOCKOUT active - manual intervention required!");
    LOG_ERROR("System will NOT automatically recover");
#else
    LOG_WARN("NO_HARDWARE mode: Skipping failsafe trigger for overheat");
#endif
  }
}
