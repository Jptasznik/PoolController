#ifndef HEATER_CONTROL_H
#define HEATER_CONTROL_H

#include <Arduino.h>

// ============================================
// HEATER CONTROL
// ============================================

// Initialize heater control outputs
void initHeaterControl();

// Main control system logic (called periodically)
void runControlSystem();

// Apply physical heater state to hardware
void applyHeaterState();

// Determine if heater should be on based on all conditions
bool shouldHeaterBeOn();

// Why the heater is enabled but not heating
enum HeaterBlockReason {
  BLOCK_NONE, BLOCK_NO_CLOCK, BLOCK_QUIET_HOURS, BLOCK_SENSOR, BLOCK_HEATER_SENSOR, BLOCK_RANGE, BLOCK_MIN_TEMP,
  BLOCK_MAX_TEMP, BLOCK_RUNTIME, BLOCK_AT_TEMP, BLOCK_MIN_OFF
};
HeaterBlockReason getHeaterBlockReason();

// Heater state as shown on the LCD: ON, OFF, COOL DOWN, or why it isn't heating.
// At most HEATER_TEXT_WIDTH characters.
#define HEATER_TEXT_WIDTH 9
void getHeaterDisplayText(char* buffer, size_t size);

// Emergency overheat protection check
void checkEmergencyOverheat();

#endif // HEATER_CONTROL_H
