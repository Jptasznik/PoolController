#define LOG_MODULE "BUTTONS"

#include "ButtonHandler.h"
#include "Logger.h"
#include "Config.h"
#include "StateManager.h"
#include "I2CMutex.h"
#include "SettingsManager.h"
#include "LCDDisplay.h"
#include "TaskManager.h"
#include <Adafruit_MCP23X08.h>
#include <WiFi.h>
#include <WiFiProv.h>

#if ENABLE_BUTTONS
// MCP23008 instance
Adafruit_MCP23X08 mcp;

// Button state tracking
struct ButtonState {
  bool pressed;
  bool lastState;
  bool holdHandled;  // Hold action already done for this press
  unsigned long pressStartTime;
  unsigned long lastDebounceTime;
};

ButtonState buttons[MCP23008_PIN_COUNT];  // One slot per GP pin, indexed by BUTTON_*

// Timing variables
unsigned long lastHoldCheck = 0;
#endif

// ============================================
// INITIALIZATION
// ============================================

void initButtons() {
#if ENABLE_BUTTONS
  LOG_INFO("Initializing MCP23008 button handler...");

  // Lock I2C bus for MCP23008 initialization
  I2CScopedLock i2cLock;
  if (!i2cLock.isLocked()) {
#ifndef NO_HARDWARE
    LOG_ERROR("Failed to lock I2C for MCP23008 init!");
#endif
    return;
  }

  if (!mcp.begin_I2C(MCP23008_ADDRESS)) {
#ifndef NO_HARDWARE
    LOG_ERROR("MCP23008 not found!");
#endif
    return;
  }

  LOG_INFO("MCP23008 found at address 0x20");

  // Configure all button pins as inputs with pull-ups
  for (int i = 0; i < MCP23008_PIN_COUNT; i++) {
    mcp.pinMode(i, INPUT_PULLUP);
    buttons[i].pressed = false;
    buttons[i].holdHandled = false;
    buttons[i].lastState = true;  // Pull-up means HIGH when not pressed
    buttons[i].pressStartTime = 0;
    buttons[i].lastDebounceTime = 0;
  }

  LOG_INFO("Button handler initialized");
#else
  LOG_WARN("Button handler DISABLED (ENABLE_BUTTONS not defined)");
#endif
}

// ============================================
// BUTTON SCANNING
// ============================================

void scanButtons() {
#if ENABLE_BUTTONS
  unsigned long now = millis();

  // buttonScanTask calls this every BUTTON_SCAN_INTERVAL. Don't check the interval
  // again here: 1ms of jitter would skip a whole scan.

  // Read all button states with I2C lock
  uint8_t gpio;
  {
    I2CScopedLock i2cLock;
    if (!i2cLock.isLocked()) {
      return;  // Can't access I2C, skip this scan
    }
    gpio = mcp.readGPIO();
  }  // Release I2C lock

  // Check each button
  for (int i = 0; i < MCP23008_PIN_COUNT; i++) {
    bool currentState = !(gpio & (1 << i));  // Invert because pull-up (LOW = pressed)

    // Debouncing
    if (currentState != buttons[i].lastState) {
      buttons[i].lastDebounceTime = now;
    }

    if ((now - buttons[i].lastDebounceTime) > BUTTON_DEBOUNCE_TIME) {
      // Button state is stable
      if (currentState && !buttons[i].pressed) {
        // Button just pressed - record press start time
        buttons[i].pressed = true;
        buttons[i].holdHandled = false;
        buttons[i].pressStartTime = now;
        LOG_DEBUGF("GP%d pressed", i);  // Once per press; DEBUG is not written to flash

        // Temperature acts on press. Heater and pump wait for release (below).
        if (i == BUTTON_TEMP_UP) {
          handleTempUpButton();
          requestLCDRefresh();
        } else if (i == BUTTON_TEMP_DOWN) {
          handleTempDownButton();
          requestLCDRefresh();
        }
      } else if (!currentState && buttons[i].pressed) {
        // Button just released - handle short press
        unsigned long pressDuration = now - buttons[i].pressStartTime;
        buttons[i].pressed = false;

        // Handle short press (not a hold action)
        if (pressDuration < BUTTON_SHORT_PRESS_TIME) {
          switch (i) {
            case BUTTON_HEATER:
              handleHeaterButton();
              requestControlCycle();  // Work out the new heater state now so the LCD can show it
              break;
            case BUTTON_PUMP:
              handlePumpButton();
              break;
            case BUTTON_RESET:
              // Don't handle short press for reset (only hold action)
              break;
          }
          requestLCDRefresh();
        }
      }
    }

    buttons[i].lastState = currentState;
  }
  
  // Check for hold actions
  if (now - lastHoldCheck >= BUTTON_HOLD_CHECK_INTERVAL) {
    lastHoldCheck = now;
    
    // Quiet hours override (heater button). Acts while still held, so the LCD shows it.
    ButtonState& heaterButton = buttons[BUTTON_HEATER];
    if (heaterButton.pressed && !heaterButton.holdHandled &&
        now - heaterButton.pressStartTime >= QUIET_OVERRIDE_HOLD_TIME) {
      heaterButton.holdHandled = true;
      handleHeaterHold();
      requestControlCycle();
      requestLCDRefresh();
    }

    // Emergency shutdown (pump button)
    if (buttons[BUTTON_PUMP].pressed && !buttons[BUTTON_PUMP].holdHandled) {
      unsigned long holdTime = now - buttons[BUTTON_PUMP].pressStartTime;
      if (holdTime >= EMERGENCY_SHUTDOWN_HOLD_TIME) {
        LOG_WARN("Emergency shutdown hold detected!");
        // Mark it handled rather than clearing pressed: a button still held would count as
        // a new press, and letting go would be a tap that cancels the shutdown
        buttons[BUTTON_PUMP].holdHandled = true;
        triggerEmergencyShutdown();
      }
    }

    // Factory reset (GP0 held to GND)
    if (buttons[BUTTON_RESET].pressed) {
      unsigned long holdTime = now - buttons[BUTTON_RESET].pressStartTime;
      if (holdTime >= FACTORY_RESET_HOLD_TIME) {
        LOG_WARN("Factory reset hold detected!");
        displayFactoryReset();

        // Clear WiFi credentials - disconnect and erase
        WiFi.disconnect(true, true);

        // Clear all settings
        factoryResetSettings();

        delay(2000);  // BLOCKING: Brief delay after factory reset before restart (acceptable for rare operation)
        ESP.restart();
      }
    }
  }
#else
  // Buttons disabled - do nothing
#endif
}

// ============================================
// BUTTON ACTION HANDLERS
// ============================================

void handleHeaterButton() {
  LOG_INFO("Button: Heater toggle");
  StateManager& stateMgr = StateManager::getInstance();
  setHeaterEnabledState(!stateMgr.isHeaterEnabled());

  if (stateMgr.isEmergencyShutdown()) {
    clearEmergencyShutdown();
  }
}

void handleHeaterHold() {
  LOG_INFO("Button: Heater hold");
  if (!StateManager::getInstance().isHeaterEnabled()) {
    setHeaterEnabledState(true);  // Refused during shutdown, failsafe or overheat lockout
  }
  startQuietOverride();
}

void handlePumpButton() {
  LOG_INFO("Button: Pump cycle");
  StateManager& stateMgr = StateManager::getInstance();

  if (stateMgr.isEmergencyShutdown()) {
    clearEmergencyShutdown();
  }

  // Cycle through states: OFF → LOW → HIGH → OFF
  switch (stateMgr.getPumpState()) {
    case PUMP_OFF:
      setPumpState(PUMP_LOW);
      break;
    case PUMP_LOW:
      setPumpState(PUMP_HIGH);
      break;
    case PUMP_HIGH:
      if (canPumpTurnOff()) {
        setPumpState(PUMP_OFF);
      } else {
        LOG_WARN("Cannot turn pump OFF (safety interlock)");
      }
      break;
  }
}

void handleTempUpButton() {
  LOG_INFO("Button: Temperature +1°F");
  StateManager& stateMgr = StateManager::getInstance();
  setTargetTemperature(stateMgr.getTargetTemp() + 1.0);
}

void handleTempDownButton() {
  LOG_INFO("Button: Temperature -1°F");
  StateManager& stateMgr = StateManager::getInstance();
  setTargetTemperature(stateMgr.getTargetTemp() - 1.0);
}

void handleResetButton() {
  // Only handled via hold detection in scanButtons()
  // Short press does nothing
}
