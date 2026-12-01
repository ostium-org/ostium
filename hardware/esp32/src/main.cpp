#include <Arduino.h>
#include <QrExperiment.h>
#include <ostium_core.h>
#include <string>
#include "access_panel.h"
#include "board_adapters.h"
#include "board_config.h"
#if __has_include("secrets.h")
#include "secrets.h"
#else
#include "secrets.example.h"
#endif

// Fallback
#ifndef OSTIUM_UNIT_ID
#define OSTIUM_UNIT_ID ""
#endif
#ifndef OSTIUM_QR_PUBLIC_KEY
#define OSTIUM_QR_PUBLIC_KEY ""
#endif

board::GpioLockOutput integrationLockOutput(14, true);
board::EspOneShotTimer integrationRelockTimer;
ostium::LockController lockController(integrationLockOutput, integrationRelockTimer, OSTIUM_UNLOCK_MS);
board::SerialLog serialLog;
board::MillisClock deviceClock;
ostium::EventOutbox outbox(serialLog);
ostium::CommandProcessor processor(OSTIUM_DEVICE_ID, lockController, outbox, deviceClock, serialLog);
ostium::PollScheduler scheduler;
ostium::ServerClock serverClock(serialLog);
ostium::EventOutbox qrOutbox(serialLog, ostium::ReportKind::Qr);
ostium::QrAccess qrAccess(lockController, qrOutbox, serverClock, deviceClock, serialLog);
board::BackendClient backend(OSTIUM_API_ROOT, OSTIUM_DEVICE_ID,
                             OSTIUM_DEVICE_TOKEN, OSTIUM_ROOT_CA, serialLog);
ostium::ReportScheduler reports(qrOutbox, backend.qrEvents(), outbox, backend);
board::WifiLink wifi(OSTIUM_WIFI_SSID, OSTIUM_WIFI_PASSWORD,
                     OSTIUM_WIFI_RETRY_MS, serialLog);

board::AccessPanel accessPanel;
board::CameraScanSource cameraScans;

static bool panelReady = false;
#ifdef OSTIUM_BENCH_TOOLS
board::SerialScanSource serialScans(Serial, serialLog);
#endif
static bool backendReady = false;
static constexpr uint32_t kNetworkCheckIntervalMs = 60000;
static uint32_t nextNetworkCheckMs = 0;
static constexpr uint32_t kMinPollIntervalMs = 1000;
static uint32_t nextCommandPollMs = 0;
static ostium::QrSettings qrSettings()
{
    ostium::QrSettings settings;
    settings.unitId = OSTIUM_UNIT_ID;
    settings.publicKey = OSTIUM_QR_PUBLIC_KEY;
    settings.keyId = OSTIUM_QR_KEY_ID;
    settings.issuer = OSTIUM_QR_ISSUER;
    settings.audience = OSTIUM_QR_AUDIENCE;
#ifdef OSTIUM_BENCH_TOOLS
    settings.allowTestKey = true;
#endif
    return settings;
}

void setup()
{
    // Initial locked output
    lockController.begin();
#ifdef OSTIUM_BENCH_TOOLS
    Serial.setRxBufferSize(OSTIUM_SERIAL_RX_BUFFER);
#endif
    Serial.begin(115200);
    Serial.println("[OSTIUM] Stage " OSTIUM_QR_STRING(OSTIUM_QR_STAGE) " - QR experiment");
    if (!integrationRelockTimer.begin())
    {
        Serial.println("[TEST] Relock timer init failed; LED grants disabled");
    }
    // Run the production verifier self-test before accepting signed scans.
    qrAccess.begin(qrSettings());
    backendReady = backend.begin();
    serialLog.write(backendReady ? "[BACKEND] Configuration OK" : "[BACKEND] Configuration failed");
    wifi.begin();
    panelReady = accessPanel.begin();
    serialLog.write(panelReady ? "[PANEL] Ready" : "[PANEL] Initialization failed");
    // Reassert locked output after camera/sensor initialization.
    lockController.lock();
    nextNetworkCheckMs = millis() + kNetworkCheckIntervalMs;
}

static void pumpScans()
{
    if (!panelReady)
        return;
    ostium::drainScans(cameraScans, qrAccess, 4, &accessPanel);
#ifdef OSTIUM_BENCH_TOOLS
    ostium::drainScans(serialScans, qrAccess, 4, &accessPanel);
#endif
}

void loop()
{
    const uint32_t nowMs = deviceClock.nowMs();

    serverClock.tick(nowMs);
    wifi.maintain(nowMs);

    if (panelReady)
    {
        accessPanel.update(nowMs);
        pumpScans();
    }

    if (wifi.connected() &&
        ostium::reached(nowMs, nextNetworkCheckMs))
    {

#ifdef OSTIUM_VERBOSE_LOGS
        serialLog.write("NET: periodic connectivity check starting");
#endif

        wifi.checkInternet();
        nextNetworkCheckMs =
            deviceClock.nowMs() + kNetworkCheckIntervalMs;
    }

    if (backendReady && wifi.connected())
    {
        const uint32_t pollNow = deviceClock.nowMs();

        if (scheduler.due(pollNow) &&
            ostium::reached(pollNow, nextCommandPollMs))
        {

            ostium::runPoll(
                backend,
                deviceClock,
                scheduler,
                processor,
                &serverClock);

            nextCommandPollMs =
                deviceClock.nowMs() + kMinPollIntervalMs;

            pumpScans();
        }

        reports.serviceOne(deviceClock);
    }

    delay(10);
}
