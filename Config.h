#ifndef CONFIG_H
#define CONFIG_H

// ============================================
// TARGET BOARD SELECTION (MUST BE FIRST - PIN DEFINITIONS DEPEND ON THIS)
// ============================================
// Select exactly ONE target board by commenting/uncommenting below.
// Pin assignments differ between boards because:
// - ESP32-S3 does not have GPIO22-25 (present on the original ESP32)
// - ESP32-S3 N16R8 modules use Octal SPI PSRAM, which reserves GPIO26-37
//   internally for the flash/PSRAM interface (unusable as GPIO)
#define BOARD_ESP32_WROOM      1   // Original ESP32-WROOM-32 38-pin dev board
#define BOARD_ESP32S3_N16R8    2   // ESP32-S3 N16R8 (16MB flash, 8MB Octal PSRAM)

#define TARGET_BOARD BOARD_ESP32_WROOM
// #define TARGET_BOARD BOARD_ESP32S3_N16R8

// ============================================
// FIRMWARE VERSION (MUST BE FIRST - REQUIRED BY SINRICPRO)
// ============================================
// Format: "major.minor.patch" (semantic versioning)
// Increment this when creating new firmware for OTA updates
#define FIRMWARE_VERSION "1.0.2"


// ============================================
// NO TASK TESTING MODE
// ============================================
// Uncomment to run without creating any tasks - NOT for production
// #define DO_NOT_CREATE_TASKS

// ============================================
// HARDWARE TESTING MODE
// ============================================
// Uncomment to run without hardware connected (for testing/development)
// Disables failsafe triggers and hardware-dependent safety reboots
// WARNING: Only use for development - NOT for production
// #define NO_HARDWARE

// ============================================
// WATCHDOG DEBUGGING MODE
// ============================================
// Uncomment to disable all watchdog timers (for debugging/development)
// Allows running tasks without watchdog resets (useful for debugging hangs)
// WARNING: Only use for debugging - NOT for production
// #define DISABLE_WATCHDOG

// ============================================
// HARDWARE COMPONENT ENABLES
// ============================================
// Comment out any component to disable it for independent testing
// Allows testing each hardware component separately
// All components enabled by default - comment out to disable specific hardware
#define ENABLE_TEMPERATURE_SENSORS 1    // DS18B20 temperature sensors
#define ENABLE_CURRENT_MONITOR 0        // ADS1115 current sensor
#define ENABLE_LCD 1                    // I2C LCD display
#define ENABLE_BUTTONS 1                // MCP23008 button interface
#define ENABLE_PUMP 1                   // Pump relay control
#define ENABLE_HEATER 1                 // Heater relay control
#define ENABLE_BLYNK 0                  // Blynk cloud integration
#define ENABLE_SINRIC 0                 // SinricPro/Alexa integration

// ============================================
// BLYNK SERVER CONFIGURATION
// ============================================
// Choose your Blynk server:
// - Blynk IoT (new): "blynk.cloud" port 80
// - Blynk Legacy (old): "blynk-cloud.com" port 80
// - Custom server: specify your own server and port
#define BLYNK_SERVER "blynk.cloud"      // Default: Blynk IoT cloud
#define BLYNK_PORT 80                    // Default: 80 (or 443 for SSL)

// ============================================
// PIN DEFINITIONS
// ============================================

#if TARGET_BOARD == BOARD_ESP32_WROOM

// Temperature Sensors (1-Wire)
// Inlet must NOT go on GPIO 34-39: those are input-only, and 1-Wire has to drive the line.
#define TEMP_INLET_PIN 27      // Gray wire
#define TEMP_HEATER_PIN 32     // Purple wire
#define TEMP_AMBIENT_PIN 16    // Orange wire - 3rd sensor, ambient/outdoor

// I2C Bus (shared by LCD and MCP23008)
#define I2C_SDA 21
#define I2C_SCL 22

// Control Outputs
#define PUMP_ENABLE_PIN 26
#define PUMP_SPEED_PIN 13    // LOW=low speed, HIGH=high speed
#define HEATER_PIN 12

#elif TARGET_BOARD == BOARD_ESP32S3_N16R8

// Temperature Sensors (1-Wire)
// GPIO 26-37 (includes WROOM pins 27 and 32) are reserved for Octal PSRAM/flash on this module
#define TEMP_INLET_PIN 7        // 27 on WROOM
#define TEMP_HEATER_PIN 5       // was 32
#define TEMP_AMBIENT_PIN 6      // 16 on WROOM - 3rd sensor - ambient/outdoor temperature

// I2C Bus (shared by LCD and MCP23008)
#define I2C_SDA 21               // unchanged - valid & free on ESP32-S3
#define I2C_SCL 14               // was 22 - GPIO22 does not exist on ESP32-S3

// Control Outputs
// Original PUMP_ENABLE_PIN (26) is reserved for Octal PSRAM/flash on this module
#define PUMP_ENABLE_PIN 4        // was 26
#define PUMP_SPEED_PIN 13        // unchanged - LOW=low speed, HIGH=high speed
#define HEATER_PIN 12            // unchanged

#else
#error "TARGET_BOARD not set to a supported value - see TARGET BOARD SELECTION above"
#endif

// NOTE: For hardware-level relay interlock protection, you can optionally
// add SN74LS08N (AND gate) and SN74LS04N (inverter) logic gates between
// the ESP32 outputs and relay inputs to ensure only one relay is active
// at a time. See RELAY_INTERLOCK_LOGIC.md for complete implementation.
// The code above remains unchanged - the hardware enforces mutual exclusion.

// ============================================
// I2C ADDRESSES
// ============================================
#define LCD_ADDRESS 0x27      // or 0x3F depending on LCD module
#define MCP23008_ADDRESS 0x20
#define ADS1115_ADDRESS 0x48  // ADC for current sensor

// ============================================
// MCP23008 BUTTON PIN ASSIGNMENTS
// ============================================
// Matches the wiring on the board (4 buttons on GP4-GP7; GP1-GP3 unused).
#define BUTTON_TEMP_UP 4       // GP4 - Red wire
#define BUTTON_TEMP_DOWN 5     // GP5 - Blue wire
#define BUTTON_HEATER 6        // GP6 - White wire (hold 3s = override quiet hours)
#define BUTTON_PUMP 7          // GP7 - Black wire (hold 10s = emergency shutdown)
#define BUTTON_RESET 0         // GP0 - no button fitted; hold GP0 to GND 5s for factory reset
#define MCP23008_PIN_COUNT 8   // GP0-GP7, all scanned

// ============================================
// TIMING CONSTANTS (milliseconds)
// ============================================
#define TEMP_READ_INTERVAL 5000       // 5 seconds
#define CURRENT_READ_INTERVAL 2000    // 2 seconds
#define LCD_UPDATE_INTERVAL 1000      // 1 second
#define BLYNK_UPDATE_INTERVAL 2000    // 2 seconds
#define SINRIC_TEMP_UPDATE_INTERVAL 30000  // 30 seconds
#define CONTROL_CYCLE_INTERVAL 1000   // 1 second - relays are only driven here, so this is the button-to-relay delay
#define BUTTON_SCAN_INTERVAL 20       // 20ms - must be well under BUTTON_DEBOUNCE_TIME or quick taps are missed
#define BUTTON_DEBOUNCE_TIME 50       // 50ms
#define BUTTON_HOLD_CHECK_INTERVAL 100  // 100ms

#define EMERGENCY_SHUTDOWN_HOLD_TIME 10000  // 10 seconds
#define FACTORY_RESET_HOLD_TIME 5000        // 5 seconds
#define QUIET_OVERRIDE_HOLD_TIME 3000       // 3 seconds - must be above BUTTON_SHORT_PRESS_TIME
#define COOLDOWN_DURATION 900000            // 15 minutes
#define COOLDOWN_SANITY_CHECK 3600000       // 1 hour - max cooldown before overflow check
#define BUTTON_SHORT_PRESS_TIME 1000        // 1 second - max duration for short press
#define WIFI_CONNECTION_TIMEOUT 10          // 10 seconds - reduced from 60

// Millis overflow detection threshold (millis() wraps at ~49.7 days)
// Used to detect invalid timestamp arithmetic when millis() overflows
#define MILLIS_OVERFLOW_THRESHOLD 0xF0000000  // ~46.6 days in milliseconds

// ============================================
// TEMPERATURE LIMITS
// ============================================
#define MIN_TARGET_TEMP 60.0
#define MAX_TARGET_TEMP 104.0
#define TEMP_DIFFERENTIAL_THRESHOLD 2.0  // °F for cooldown end
#define INVALID_TEMP_LOW 32.0
#define INVALID_TEMP_HIGH 104.0
#define MAX_HEATER_TEMP 110.0  // °F - emergency overheat cutoff
#define HEATER_SENSOR_MAX_TEMP 257.0  // °F - DS18B20 limit. Must stay above MAX_HEATER_TEMP, or overheating looks like a bad sensor
#define DS18B20_POWER_ON_TEMP_C 85.0  // °C - what the sensor reports before it has measured anything

// Heater short-cycle protection
#define HEATER_HYSTERESIS 1.0         // °F below target before the heater turns back on
#define HEATER_MIN_OFF_TIME 300000    // 5 minutes off before the heater may restart

// Sensor failsafe (counted in TEMP_READ_INTERVAL steps, 5s each)
#define SENSOR_FAILURE_READS 3    // Bad inlet readings before failsafe (~15s; heater cuts off on the first)
#define SENSOR_RECOVERY_READS 6   // Good readings in a row before failsafe clears (~30s)

// ============================================
// CURRENT SENSOR CONFIGURATION (SCT-013-000, 100A/50mA + ADS1115)
// ============================================
#define CURRENT_SENSOR_CHANNEL 0           // ADS1115 channel (A0)
#define CURRENT_SENSOR_BIAS_VOLTAGE 1.65   // Bias voltage (half of 3.3V)
#define CURRENT_SENSOR_BURDEN_RESISTOR 82.0  // Burden resistor in ohms (clips at ~28A RMS; see WIRING_GUIDE.md)
#define CURRENT_SENSOR_CT_RATIO 2000.0     // CT ratio for 100A/50mA (2000:1)
#define CURRENT_SENSOR_MAX_CURRENT 30.0    // Maximum measurable current (A)
#define CURRENT_RMS_SAMPLES 100            // ADC reads per RMS reading (~1.3ms each at 860 SPS = ~8 AC cycles)

// Current thresholds
#define CURRENT_THRESHOLD_PUMP_RUNNING 0.5  // Minimum current to consider pump running (A)
#define CURRENT_THRESHOLD_OVERCURRENT 25.0  // Overcurrent alarm threshold (A)
#define CURRENT_FAILURE_DETECTION_DELAY 5000  // Wait time before reporting pump failure (ms)

// ============================================
// BLYNK CONFIGURATION
// ============================================
#define BLYNK_TEMPLATE_ID "TMPL2oQXCsxt1"
#define BLYNK_TEMPLATE_NAME "Pool Controller"

// Virtual Pin Assignments
#define VPIN_INLET_TEMP V0
#define VPIN_HEATER_TEMP V1
#define VPIN_TARGET_TEMP V2
#define VPIN_HEATER_ENABLE V3
#define VPIN_PUMP_ENABLE V4
#define VPIN_PUMP_SPEED V5
#define VPIN_MAX_RUNTIME V6
#define VPIN_HEATER_START_HOUR V7
#define VPIN_HEATER_END_HOUR V8
#define VPIN_PUMP_RUNTIME_TODAY V9
#define VPIN_AMBIENT_TEMP V10    // 3rd temperature sensor
#define VPIN_PUMP_CURRENT V11    // Pump current reading
#define VPIN_PUMP_FAILURE_ALERT V12  // Pump failure alert
#define VPIN_MIN_HEATER_TEMP V13 // Minimum water temp to allow heater ON
#define VPIN_MAX_HEATER_TEMP V14 // Maximum water temp to allow heater ON
#define VPIN_LOG_LEVEL V15       // Log level control (0=DEBUG, 1=INFO, 2=WARN, 3=ERROR)
#define VPIN_LOG_BUFFER_SIZE V16 // Log buffer size (12-100 entries)

// ============================================
// WIFI PROVISIONING
// ============================================

#define ENABLE_WIFI_PROV            1


// These enable BlueTooth Provisioning, but will likely create a binary too big for a 4 MB chip with OTA enabled
//
// #define CONFIG_BLUEDROID_ENABLED_1  1
// #define CONFIG_NIMBLE_ENABLED_1    1

#define WIFI_PROV_SERVICE_NAME "POOL_CTRL"
#define WIFI_PROV_POP "pool1234"

// WiFi Failure Detection
#define WIFI_MAX_BOOT_FAILURES 5        // Clear credentials after this many consecutive boot failures
#define WIFI_FAILURE_RESET_DELAY 3000   // Delay before reset (ms)
#define WIFI_CRED_VALIDATION_TIMEOUT 60000  // 60 seconds (1 minute) - timeout for credential validation

// WiFi Runtime Failure Detection
#define WIFI_DISCONNECT_WINDOW 600000         // 10 minutes - time window for disconnect tracking
#define WIFI_MAX_DISCONNECTS 10               // Max disconnects in time window before reset
#define WIFI_RUNTIME_CHECK_INTERVAL 10000     // 10 seconds - how often to check runtime failures


// ============================================
// NTP CONFIGURATION
// ============================================
#define NTP_SERVER1 "pool.ntp.org"
#define NTP_SERVER2 "time.nist.gov"
#define CLOCK_VALID_AFTER 1704067200  // 2024-01-01 UTC. Earlier means NTP has not set the clock
#define GMT_OFFSET_SEC -18000      // EST: -5 hours
#define DAYLIGHT_OFFSET_SEC 3600   // DST: +1 hour

// ============================================
// DEFAULT SETTINGS
// ============================================
#define DEFAULT_TARGET_TEMP 78.0
#define DEFAULT_MAX_RUNTIME_HOURS 8.0
#define DEFAULT_HEATER_START_HOUR 6
#define DEFAULT_HEATER_END_HOUR 22
#define DEFAULT_MIN_HEATER_TEMP 50.0  // Minimum water temp to allow heater (°F)
#define DEFAULT_MAX_HEATER_TEMP 95.0  // Maximum water temp cutoff (°F)

// ============================================
// LOGGING BUFFER SIZE
// ============================================
#define MIN_LOG_BUFFER_SIZE 12    // Minimum log entries in NVS
#define MAX_LOG_BUFFER_SIZE 100   // Maximum log entries in NVS
#define DEFAULT_LOG_BUFFER_SIZE 12  // Default buffer size
#define LOG_RETRIEVAL_BUFFER_SIZE 8192  // Buffer size for retrieving logs from NVS

// ============================================
// CURRENT SENSOR CALIBRATION
// ============================================
#define CURRENT_CALIBRATION_SAMPLES 100  // Number of samples for calibration
#define CURRENT_SAMPLE_DELAY_MS 20       // Delay between ADC samples (ms)

// ============================================
// TASK STACK MONITORING
// ============================================
#define STACK_WARNING_THRESHOLD 512      // Warn when stack has less than this many bytes free
#define STACK_MONITOR_INTERVAL 300000    // Check stack usage every 5 minutes (ms)

// ============================================
// HEAP MONITORING
// ============================================
#define HEAP_MONITOR_INTERVAL 60000      // Check heap every 1 minute (ms)
#define HEAP_WARNING_THRESHOLD 10000     // Warn when free heap drops below this (bytes)

// ============================================
// OTA (OVER-THE-AIR) UPDATE CONFIGURATION
// ============================================
#define ENABLE_SINRIC_OTA 1                   // Enable SinricPro OTA updates
#define OTA_UPDATE_TIMEOUT 300000              // 5 minutes - max time for OTA update
#define OTA_SAFETY_SHUTDOWN_DELAY 2000         // 2 seconds - delay before starting OTA

#endif // CONFIG_H
