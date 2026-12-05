#define LOG_MODULE "BUTTONS"

#include "ButtonHandler.h"
#include "Logger.h"
#include "Config.h"
#include "StateManager.h"
#include "I2CMutex.h"
#include "SettingsManager.h"
#include "LCDDisplay.h"
#include <Adafruit_MCP23X08.h>
#include <WiFi.h>
#include <WiFiProv.h>

#if ENABLE_BUTTONS
// MCP23008 instance
Adafruit_MCP23X08 mcp;

// Button slots. Each slot maps to an MCP23008 pin from Config.h, so the
// array index (0-3) is independent of the GP pin number (0-7).
enum ButtonIndex {
  BTN_IDX_HEATER = 0,
  BTN_IDX_PUMP,
  BTN_IDX_TEMP_UP,
  BTN_IDX_TEMP_DOWN,
  NUM_BUTTONS
};

static const uint8_t buttonPins[NUM_BUTTONS] = {
  BUTTON_HEATER,     // BTN_IDX_HEATER
  BUTTON_PUMP,       // BTN_IDX_PUMP
  BUTTON_TEMP_UP,    // BTN_IDX_TEMP_UP
  BUTTON_TEMP_DOWN   // BTN_IDX_TEMP_DOWN
};

static_assert(BUTTON_HEATER <= 7 && BUTTON_PUMP <= 7 &&
              BUTTON_TEMP_UP <= 7 && BUTTON_TEMP_DOWN <= 7,
              "MCP23008 only has GP0-GP7");

// Button state tracking
struct ButtonState {
  bool pressed;
  bool lastState;
  unsigned long pressStartTime;
  unsigned long lastDebounceTime;
  bool holdConsumed;  // A hold action fired - ignore until released
};

ButtonState buttons[NUM_BUTTONS];

// Timing variables
unsigned long lastButtonScan = 0;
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

  LOG_INFOF("MCP23008 found at address 0x%02X", MCP23008_ADDRESS);

  // Configure each button pin as input with pull-up
  for (int i = 0; i < NUM_BUTTONS; i++) {
    mcp.pinMode(buttonPins[i], INPUT_PULLUP);
    buttons[i].pressed = false;
    buttons[i].lastState = false;  // Not pressed (pull-up reads HIGH)
    buttons[i].pressStartTime = 0;
    buttons[i].lastDebounceTime = 0;
    buttons[i].holdConsumed = false;
  }

  LOG_INFOF("Button handler initialized (Heater=GP%d Pump=GP%d TempUp=GP%d TempDown=GP%d)",
            BUTTON_HEATER, BUTTON_PUMP, BUTTON_TEMP_UP, BUTTON_TEMP_DOWN);
#else
  LOG_WARN("Button handler DISABLED (ENABLE_BUTTONS not defined)");
#endif
}

// ============================================
// BUTTON SCANNING
// ============================================

#if ENABLE_BUTTONS
static void handleShortPress(int idx) {
  switch (idx) {
    case BTN_IDX_HEATER:
      handleHeaterButton();
      break;
    case BTN_IDX_PUMP:
      handlePumpButton();
      break;
    case BTN_IDX_TEMP_UP:
      handleTempUpButton();
      break;
    case BTN_IDX_TEMP_DOWN:
      handleTempDownButton();
      break;
  }
}
#endif

void scanButtons() {
#if ENABLE_BUTTONS
  unsigned long now = millis();

  // Scan buttons at regular interval
  if (now - lastButtonScan < BUTTON_SCAN_INTERVAL) {
    return;
  }
  lastButtonScan = now;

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
  for (int i = 0; i < NUM_BUTTONS; i++) {
    bool currentState = !(gpio & (1 << buttonPins[i]));  // Invert because pull-up (LOW = pressed)

    // Debouncing
    if (currentState != buttons[i].lastState) {
      buttons[i].lastDebounceTime = now;
    }

    if ((now - buttons[i].lastDebounceTime) > BUTTON_DEBOUNCE_TIME) {
      // Button state is stable
      if (currentState && !buttons[i].pressed && !buttons[i].holdConsumed) {
        // Button just pressed - record press start time
        buttons[i].pressed = true;
        buttons[i].pressStartTime = now;
      } else if (!currentState) {
        if (buttons[i].pressed) {
          // Button just released - handle short press (not a hold action)
          unsigned long pressDuration = now - buttons[i].pressStartTime;
          buttons[i].pressed = false;
          if (pressDuration < BUTTON_SHORT_PRESS_TIME) {
            handleShortPress(i);
          }
        }
        buttons[i].holdConsumed = false;  // Released - re-arm
      }
    }

    buttons[i].lastState = currentState;
  }

  // Check for hold actions
  if (now - lastHoldCheck >= BUTTON_HOLD_CHECK_INTERVAL) {
    lastHoldCheck = now;

    // Emergency shutdown (hold Pump button)
    if (buttons[BTN_IDX_PUMP].pressed) {
      unsigned long holdTime = now - buttons[BTN_IDX_PUMP].pressStartTime;
      if (holdTime >= EMERGENCY_SHUTDOWN_HOLD_TIME) {
        LOG_WARN("Emergency shutdown hold detected!");
        triggerEmergencyShutdown();
        buttons[BTN_IDX_PUMP].pressed = false;  // Prevent repeat
        buttons[BTN_IDX_PUMP].holdConsumed = true;
      }
    }

    // Factory reset (hold Temp Up + Temp Down together - no dedicated reset button)
    if (buttons[BTN_IDX_TEMP_UP].pressed && buttons[BTN_IDX_TEMP_DOWN].pressed) {
      // Time since BOTH were down = time since the later of the two presses
      unsigned long upHeld = now - buttons[BTN_IDX_TEMP_UP].pressStartTime;
      unsigned long downHeld = now - buttons[BTN_IDX_TEMP_DOWN].pressStartTime;
      unsigned long holdTime = (upHeld < downHeld) ? upHeld : downHeld;
      if (holdTime >= FACTORY_RESET_HOLD_TIME) {
        LOG_WARN("Factory reset hold detected (Temp Up + Temp Down)!");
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
