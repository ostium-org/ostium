// BASELINE TEST FILE

#include <Arduino.h>
#include "access_panel.h"
#include <ostium_core.h>
#include <esp_camera.h>
#include <ESP32QRCodeReader.h>
#include <QrExperiment.h>
#include <LiquidCrystal.h>
#include <DHT.h>
#include <math.h>
#include <string.h>

#ifdef OSTIUM_CAMERA_PREVIEW
#include <CameraPreview.h>
#endif

namespace board
{
    namespace
    {

// ==================================================
// PIN CONFIGURATION
// ==================================================

// DHT11
#define DHTPIN 19
#define DHTTYPE DHT11

// KY-037 analog output
#define SOUND_ANALOG_PIN 1

// Active-high LED (with series resistor)
#define LED_PIN 14

// LCD1602: RS, E, D4, D5, D6, D7
#define LCD_RS 2
#define LCD_EN 41
#define LCD_D4 42
#define LCD_D5 47
#define LCD_D6 21
#define LCD_D7 20

        // ==================================================
        // CAMERA PIN MAPPING: FREENOVE ESP32-S3 WROOM
        // These are the pins from your working camera test.
        // ==================================================

        CameraPins cameraPins = {
            -1, // PWDN
            -1, // RESET
            15, // XCLK
            4,  // SIOD
            5,  // SIOC
            16, // Y9
            17, // Y8
            18, // Y7
            12, // Y6
            10, // Y5
            8,  // Y4
            9,  // Y3
            11, // Y2
            6,  // VSYNC
            7,  // HREF
            13  // PCLK
        };

        // ==================================================
        // SENSOR AND LCD OBJECTS
        // ==================================================

        DHT dht(DHTPIN, DHTTYPE);

        // Stage 1: construct the LCD before setup(), as in the newer AccessPanel.
        LiquidCrystal lcd(LCD_RS, LCD_EN, LCD_D4, LCD_D5, LCD_D6, LCD_D7);

        // Stage 11: match AccessPanel's DHT -> LCD -> QR reader construction order.
        ESP32QRCodeReader reader(cameraPins, OSTIUM_QR_FRAME);

        // ==================================================
        // SOUND RMS CONFIGURATION
        // ==================================================

#define SAMPLE_WINDOW_MS 50

        bool initialized = false;
        PanelTelemetry currentTelemetry{}; // Initialized in begin(), before scanning.
        uint16_t soundDiagnosticMin = 4095;
        uint16_t soundDiagnosticMax = 0;
        double soundDiagnosticSum = 0.0;
        uint32_t soundDiagnosticCount = 0;
        bool dhtLastReadValid = false;
        bool dhtWarningActive = false;
        uint32_t dhtLastSuccessMs = 0;

        uint32_t soundWindowStart = 0;
        uint32_t soundSampleCount = 0;
        double soundSum = 0.0;
        double soundSumSquares = 0.0;

        // ==================================================
        // SENSOR VALUES AND TIMERS
        // ==================================================

        unsigned long lastSensorRead = 0;
        unsigned long lastDisplayUpdate = 0;

        const unsigned long SENSOR_INTERVAL_MS = 2000;
        const unsigned long DISPLAY_INTERVAL_MS = 500;

        bool messageActive = false;
        uint32_t messageUntil = 0;

        // ==================================================
        // SOUND RMS CALCULATOR
        // ==================================================

        // One sample per loop; non-blocking RMS.
        void updateSound(uint32_t nowMs)
        {
            const uint16_t reading = analogRead(SOUND_ANALOG_PIN);
            soundDiagnosticSum += reading;
            ++soundDiagnosticCount;
            if (reading < soundDiagnosticMin)
                soundDiagnosticMin = reading;
            if (reading > soundDiagnosticMax)
                soundDiagnosticMax = reading;
            soundSum += reading;
            soundSumSquares += static_cast<double>(reading) * reading;
            ++soundSampleCount;

            if (nowMs - soundWindowStart < SAMPLE_WINDOW_MS)
            {
                return;
            }
            if (soundSampleCount >= 2)
            {
                const double mean = soundSum / soundSampleCount;
                const double meanSquares = soundSumSquares / soundSampleCount;
                currentTelemetry.soundRMS = sqrt(fmax(0.0, meanSquares - mean * mean));
            }
            soundWindowStart = nowMs;
            soundSampleCount = 0;
            soundSum = 0.0;
            soundSumSquares = 0.0;
        }

        // ==================================================
        // LCD MESSAGE HELPER
        // ==================================================

        // Stage 08: write both fixed-width rows without lcd.clear().
        void writeLCDMessage(const char *line1, const char *line2)
        {
            char row1[17] = {};
            char row2[17] = {};
            snprintf(row1, sizeof(row1), "%-16.16s", line1 ? line1 : "");
            snprintf(row2, sizeof(row2), "%-16.16s", line2 ? line2 : "");
            lcd.setCursor(0, 0);
            lcd.print(row1);
            lcd.setCursor(0, 1);
            lcd.print(row2);
        }

        void showPanelMessage(const char *line1, const char *line2)
        {
            messageActive = false;
            writeLCDMessage(line1, line2);
        }

        void showTimedMessage(const char *line1, const char *line2, uint32_t durationMs)
        {
            writeLCDMessage(line1, line2);
            messageActive = true;
            messageUntil = millis() + durationMs;
        }

        void updateMessageTimer(uint32_t nowMs)
        {
            if (messageActive && static_cast<int32_t>(nowMs - messageUntil) >= 0)
            {
                messageActive = false;
                lastDisplayUpdate = 0;
            }
        }

        // ==================================================
        // SENSOR LCD UPDATE
        // ==================================================

        void updateLCD()
        {
            if (messageActive)
            {
                return;
            }
            char line1[17];
            char line2[17];
            if (isnan(currentTelemetry.temperature) || isnan(currentTelemetry.humidity))
            {
                snprintf(line1, sizeof(line1), "T:--.-C H:--%%");
            }
            else
            {
                snprintf(line1, sizeof(line1), "T:%4.1fC H:%2.0f%%", currentTelemetry.temperature, currentTelemetry.humidity);
            }
            snprintf(line2, sizeof(line2), "Sound RMS:%5.1f", currentTelemetry.soundRMS);
            writeLCDMessage(line1, line2);
        }

        // ==================================================
        // QR CODE PROCESSING
        // ==================================================

        static QRCodeData &cameraDecodeBuffer()
        {
            static QRCodeData decode;
            return decode;
        }

        // ==================================================
        // SETUP
        // ==================================================

    } // namespace
} // namespace board

bool board::CameraScanSource::next(ostium::QrScan *scan)
{
    if (!initialized || scan == nullptr)
    {
        return false;
    }
    QRCodeData &decode = cameraDecodeBuffer();
    static uint32_t lastCameraStatusMs = 0;
    if (millis() - lastCameraStatusMs >= 3000)
    {
        lastCameraStatusMs = millis();
        Serial.println("[CAMERA] Running - waiting for QR code...");
    }
    while (reader.receiveQrCode(&decode, 0))
    {
        Serial.println("[CAMERA] QR decoding result received.");
        Serial.printf("[CAMERA] Decode valid: %s\n", decode.valid ? "YES" : "NO");
        Serial.printf("[CAMERA] Payload length: %u bytes\n",
                      static_cast<unsigned int>(decode.payloadLen));
        // The invalid result contains a decoder error in the compatible reader.
        // Print only recognized error strings, never arbitrary QR payloads.
        if (!decode.valid)
        {
            static const char *const errors[] = {
                "Invalid grid size", "Invalid version", "Format data ECC failure",
                "ECC failure", "Unknown data type", "Data overflow", "Data underflow",
                "Unknown error", "payload too long"};
            const char *reason = "Unknown decoder error";
            for (const char *error : errors)
            {
                const size_t len = strlen(error);
                if (static_cast<size_t>(decode.payloadLen) == len &&
                    len < sizeof(decode.payload) &&
                    memcmp(decode.payload, error, len) == 0)
                {
                    reason = error;
                    break;
                }
            }
            Serial.printf("[CAMERA] Actual decoder error: %s\n", reason);
        }
        if (ostium::scanFromCameraDecode(
                decode.valid,
                decode.payload,
                decode.payloadLen,
                sizeof(decode.payload) - 1,
                decode.decodedAtMs,
                scan))
        {
            Serial.println("[CAMERA] QR successfully converted into a scan.");
            return true;
        }
        Serial.println("[CAMERA] QR result rejected by scan parser.");
    }
    return false;
}

bool board::AccessPanel::begin()
{
    // Stage 14: remove the serial startup delay, as in the target main.cpp.

    if (!psramFound())
        Serial.println("[CAMERA] ERROR: PSRAM not detected");

    // Stage 30C: main.cpp owns lock output initialization.

    // ----------------------------------------------
    // 1. Initialize camera.
    // ----------------------------------------------

    Serial.println("[CAMERA] Initializing QR camera...");
    reader.cameraConfig.fb_location = CAMERA_FB_IN_PSRAM;
    reader.cameraConfig.grab_mode = CAMERA_GRAB_WHEN_EMPTY;

    QRCodeReaderSetupErr cameraResult = reader.setup();

    if (cameraResult != SETUP_OK)
    {
        Serial.printf(
            "QR camera setup failed. Error: %d\n",
            (int)cameraResult);

        return false;
    }

    // Keep the orientation from your working camera test.
    sensor_t *sensor = esp_camera_sensor_get();

    if (sensor != nullptr)
    {
        sensor->set_hmirror(sensor, 1);
        sensor->set_vflip(sensor, 0);
        sensor->set_sharpness(sensor, 2);
        sensor->set_contrast(sensor, 2);
        sensor->set_brightness(sensor, -1);
    }

    // ----------------------------------------------
    // 2. Reassert LED output AFTER camera initialization.
    // ----------------------------------------------

    // ----------------------------------------------
    // 3. Begin the globally constructed LCD AFTER LED initialization.
    // ----------------------------------------------

    lcd.begin(16, 2);
    showPanelMessage("Ostium Core", "Starting...");

    // ----------------------------------------------
    // 4. Initialize sensors.
    // ----------------------------------------------

    analogReadResolution(12);
    pinMode(SOUND_ANALOG_PIN, INPUT);

    dht.begin();

    // Stage 13: initialize telemetry without synchronous startup samples,
    // matching the target AccessPanel's sensor startup.
    currentTelemetry.temperature = NAN;
    currentTelemetry.humidity = NAN;
    currentTelemetry.soundRMS = 0.0f;
    lastSensorRead = millis();
    soundWindowStart = millis();

    updateLCD();

    // ----------------------------------------------
    // 5. Start QR decoding task.
    // ----------------------------------------------

#ifdef OSTIUM_CAMERA_PREVIEW
    camera_preview::begin();
#endif
    Serial.println("[CAMERA] Starting QR decoder task");
    reader.beginOnCore(1);
    initialized = true;
    Serial.println("[CAMERA] Ready to scan");

    showPanelMessage("Ready to scan", "Show QR code");

    return true;
}

// ==================================================
// MAIN LOOP
// ==================================================

void board::AccessPanel::update(uint32_t nowMs)
{
    if (!initialized)
        return;
    // Stage 17: update panel hardware before consuming decoded scans.
    // Stage 10: continue sampling during actions; the LCD timer protects messages.
    unsigned long currentTime = nowMs;
    // Preserve the Stage 30I time refresh.
    currentTime = millis();
    updateMessageTimer(currentTime);
    updateSound(currentTime);

    // ----------------------------------------------
    // Temperature and currentTelemetry.humidity every 2 seconds.
    // ----------------------------------------------

    if (currentTime - lastSensorRead >= SENSOR_INTERVAL_MS)
    {
        lastSensorRead = currentTime;

        float newTemperature = dht.readTemperature();
        float newHumidity = dht.readHumidity();

        if (!isnan(newTemperature) && !isnan(newHumidity))
        {
            currentTelemetry.temperature = newTemperature;
            currentTelemetry.humidity = newHumidity;
            dhtLastReadValid = true;
            if (dhtWarningActive)
                Serial.println("[SENSOR] DHT11 recovered");
            dhtWarningActive = false;
            dhtLastSuccessMs = currentTime;
        }
        else
        {
            dhtLastReadValid = false;
            if (!dhtWarningActive)
                Serial.println("[SENSOR] DHT11 reading failed");
            dhtWarningActive = true;
        }
#ifdef OSTIUM_VERBOSE_LOGS
        Serial.println("========== ACCESS PANEL SENSORS ==========");
        if (dhtLastReadValid)
        {
            Serial.printf("Temperature: %.1f C\n", currentTelemetry.temperature);
            Serial.printf("Humidity:    %.1f %%\n", currentTelemetry.humidity);
        }
        else
        {
            Serial.println("Temperature: unavailable");
            Serial.println("Humidity:    unavailable");
            if (dhtLastSuccessMs != 0)
            {
                Serial.printf("Last successful DHT11 reading: %lu ms ago\n",
                              static_cast<unsigned long>(currentTime - dhtLastSuccessMs));
            }
        }
        Serial.printf("Sound RMS:   %.2f ADC\n", currentTelemetry.soundRMS);
        Serial.printf("Sound Avg:   %.1f ADC\n",
                      soundDiagnosticCount ? soundDiagnosticSum / soundDiagnosticCount : 0.0);
        Serial.printf("Sound Min:   %u ADC\n", static_cast<unsigned>(soundDiagnosticCount ? soundDiagnosticMin : 0));
        Serial.printf("Sound Max:   %u ADC\n", static_cast<unsigned>(soundDiagnosticMax));
        Serial.println("==========================================");
#endif
        soundDiagnosticMin = 4095;
        soundDiagnosticMax = 0;
        soundDiagnosticSum = 0.0;
        soundDiagnosticCount = 0;
    }

    // ----------------------------------------------
    // Sound RMS, LCD, and serial output every 500 ms.
    // ----------------------------------------------

    if (currentTime - lastDisplayUpdate >= DISPLAY_INTERVAL_MS)
    {
        lastDisplayUpdate = currentTime;

        // Stage 07: currentTelemetry.soundRMS is maintained by updateSound().
        updateLCD();

#ifdef OSTIUM_VERBOSE_LOGS
        Serial.print("Temperature: ");
        Serial.print(currentTelemetry.temperature);
        Serial.print(" C | Humidity: ");
        Serial.print(currentTelemetry.humidity);
        Serial.print(" % | Sound RMS: ");
        Serial.println(currentTelemetry.soundRMS, 1);
#endif
    }
}

const board::PanelTelemetry &board::AccessPanel::telemetry() const
{
    return currentTelemetry;
}

void board::AccessPanel::show(ostium::QrSignal signal)
{
    if (!initialized)
        return;
    // GPIO 14 is owned exclusively by LockController. No panel LED patterns.
    switch (signal)
    {
    case ostium::QrSignal::Granted:
        showTimedMessage("ACCESS GRANTED", "Welcome!", 3000);
        break;
    case ostium::QrSignal::Denied:
        showTimedMessage("ACCESS DENIED", "Try again later", 3000);
        break;
    case ostium::QrSignal::Wait:
        showTimedMessage("PLEASE WAIT", "Show code again", 3000);
        break;
    case ostium::QrSignal::None:
        break;
    }
}

void board::AccessPanel::showMessage(const char *line1, const char *line2)
{
    if (!initialized)
        return;
    showPanelMessage(line1, line2);
}