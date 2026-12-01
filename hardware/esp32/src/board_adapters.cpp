#include "board_adapters.h"
#include <WiFi.h>
#include <utility>
// Optional diagnostics; keep core SerialLog and all error logs unchanged.
#ifdef OSTIUM_VERBOSE_LOGS
#define OSTIUM_VERBOSE_LOG(...) log_.write(__VA_ARGS__)
#else
#define OSTIUM_VERBOSE_LOG(...) ((void)0)
#endif
namespace board
{
  namespace
  {
    // The response body as the WiFiClient delivers it, for ostium::readBody.
    // HTTPClient's own writeToStream waits with no deadline while the connection
    // stays open, so a stalled server would block the loop.
    class ClientSource : public ostium::ByteSource
    {
    public:
      explicit ClientSource(WiFiClient &client) : client_(client) {}
      size_t available() override
      {
        const int count = client_.available();
        return count > 0 ? static_cast<size_t>(count) : 0;
      }
      int read() override
      {
        return client_.read();
      }
      bool connected() override
      {
        return client_.connected();
      }
      void wait() override
      {
        delay(1);
      }

    private:
      WiFiClient &client_;
    };
    int statusFor(ostium::BodyResult result)
    {
      switch (result)
      {
      case ostium::BodyResult::TimedOut:
        return HTTPC_ERROR_READ_TIMEOUT;
      case ostium::BodyResult::Closed:
        return HTTPC_ERROR_CONNECTION_LOST;
      case ostium::BodyResult::TooLarge:
        return HTTPC_ERROR_TOO_LESS_RAM;
      default:
        return HTTPC_ERROR_ENCODING;
      }
    }
    const char *wifiStatusName(wl_status_t status)
    {
      switch (status)
      {
      case WL_IDLE_STATUS:
        return "IDLE";
      case WL_NO_SSID_AVAIL:
        return "SSID NOT FOUND";
      case WL_SCAN_COMPLETED:
        return "SCAN COMPLETED";
      case WL_CONNECTED:
        return "CONNECTED";
      case WL_CONNECT_FAILED:
        return "CONNECTION FAILED";
      case WL_CONNECTION_LOST:
        return "CONNECTION LOST";
      case WL_DISCONNECTED:
        return "DISCONNECTED";
      default:
        return "UNKNOWN";
      }
    }
    const char *kCollectedHeaders[] = {"Transfer-Encoding"};
  } // namespace
  void GpioLockOutput::write(bool unlocked)
  {
    // The level first, so the pin never drives the other level, even for an
    // instant.
    digitalWrite(pin_, unlocked == activeHigh_ ? HIGH : LOW);
    // Then the output driver, on every write. If other setup code turned the
    // driver off, the level would only reach the output latch, and the pin
    // wouldn't switch.
    pinMode(pin_, OUTPUT);
  }
  bool EspOneShotTimer::begin()
  {
    if (handle_ != nullptr)
    {
      return true;
    }
    esp_timer_create_args_t args = {};
    args.callback = &EspOneShotTimer::dispatch;
    args.arg = this;
    args.dispatch_method = ESP_TIMER_TASK;
    args.name = "ostium-relock";
    return esp_timer_create(&args, &handle_) == ESP_OK;
  }
  bool EspOneShotTimer::start(uint32_t delayMs,
                              Callback callback,
                              void *context)
  {
    if (handle_ == nullptr)
    {
      return false;
    }
    // Stop an existing timer before restarting it.
    esp_timer_stop(handle_);
    callback_ = callback;
    context_ = context;
    return esp_timer_start_once(
               handle_,
               static_cast<uint64_t>(delayMs) * 1000) == ESP_OK;
  }
  void EspOneShotTimer::cancel()
  {
    if (handle_ != nullptr)
    {
      esp_timer_stop(handle_);
    }
  }
  void EspOneShotTimer::dispatch(void *self)
  {
    EspOneShotTimer *timer = static_cast<EspOneShotTimer *>(self);
    const Callback callback = timer->callback_;
    if (callback != nullptr)
    {
      callback(timer->context_);
    }
  }
  void SerialLog::write(const std::string &message)
  {
    Serial.printf("[%lu] %s\n",
                  static_cast<unsigned long>(millis()),
                  message.c_str());
  }
  BackendClient::BackendClient(const char *apiRoot,
                               const char *deviceId,
                               const char *deviceToken,
                               const char *rootCa,
                               ostium::Log &log)
      : root_(apiRoot),
        deviceId_(deviceId),
        authorization_(String("Bearer ") + deviceToken),
        rootCa_(rootCa),
        log_(log) {}
  bool BackendClient::begin()
  {
    while (root_.endsWith("/"))
    {
      root_.remove(root_.length() - 1);
    }
    if (deviceId_.isEmpty() || authorization_ == "Bearer ")
    {
      log_.write(
          "ERROR: OSTIUM_DEVICE_ID and OSTIUM_DEVICE_TOKEN must be set; not polling");
      return false;
    }
    if (root_.startsWith("https://"))
    {
      if (rootCa_ == nullptr || rootCa_[0] == '\0')
      {
        log_.write(
            "ERROR: OSTIUM_ROOT_CA is empty for an https:// root; not polling");
        return false;
      }
      secureClient_.setCACert(rootCa_);
      secureClient_.setHandshakeTimeout(kTimeoutMs / 1000);
      client_ = &secureClient_;
      OSTIUM_VERBOSE_LOG("Backend transport configured for HTTPS");
    }
    else if (root_.startsWith("http://"))
    {
#ifdef OSTIUM_ALLOW_PLAIN_HTTP
      log_.write(
          "WARNING: bench build using plain HTTP to " +
          std::string(root_.c_str()));
      client_ = &plainClient_;
#else
      log_.write(
          "ERROR: an http:// root needs the esp32s3-bench build; not polling");
      return false;
#endif
    }
    else
    {
      log_.write(
          "ERROR: OSTIUM_API_ROOT must start with https://; not polling");
      return false;
    }
    commandsUrl_ = root_ + "/devices/" + deviceId_ + "/commands";
    eventsUrl_ = root_ + "/devices/" + deviceId_ + "/events";
    qrEventsUrl_ = root_ + "/devices/" + deviceId_ + "/qr-events";
    http_.setReuse(true);
    OSTIUM_VERBOSE_LOG("Backend URLs configured");
    return true;
  }
  int BackendClient::get(std::string &body)
  {
    return send(commandsUrl_, nullptr, &body);
  }
  int BackendClient::post(const std::string &body)
  {
    return send(eventsUrl_, &body, nullptr);
  }
  int BackendClient::postQrEvent(const std::string &body)
  {
    return send(qrEventsUrl_, &body, nullptr);
  }
  int BackendClient::send(const String &url,
                          const std::string *requestBody,
                          std::string *responseBody)
  {
    const char *endpoint = url == commandsUrl_ ? "commands" : url == qrEventsUrl_ ? "qr-events"
                                                          : url == eventsUrl_     ? "events"
                                                                                  : "request";
    const std::string prefix = std::string("[API] ") +
                               (requestBody != nullptr ? "POST " : "GET ") + endpoint;
    if (client_ == nullptr)
    {
      log_.write(prefix + " FAILED (backend not configured)");
      return HTTPC_ERROR_CONNECTION_REFUSED;
    }
    OSTIUM_VERBOSE_LOG(std::string("HTTP: starting ") + std::string(url.c_str()));
    if (!http_.begin(*client_, url))
    {
      log_.write(prefix + " FAILED (HTTP initialization)");
      return HTTPC_ERROR_CONNECTION_REFUSED;
    }
    http_.setConnectTimeout(kTimeoutMs);
    http_.setTimeout(kTimeoutMs);
    // Collecting again resets the value, so it never comes from an
    // earlier response.
    http_.collectHeaders(kCollectedHeaders, 1);
    http_.addHeader("Authorization", authorization_);
    int status;
    if (requestBody != nullptr)
    {
      http_.addHeader("Content-Type", "application/json");
      status = http_.POST(
          reinterpret_cast<uint8_t *>(
              const_cast<char *>(requestBody->data())),
          requestBody->size());
    }
    else
    {
      status = http_.GET();
    }
    std::string bodyWarning;
    // Read every body, including event responses, so no unread bytes
    // are left on the reused connection for the next request.
    // A 204 or 304 has no body.
    if (status > 0 && status != 204 && status != 304)
    {
      std::string discarded;
      std::string &body =
          responseBody != nullptr ? *responseBody : discarded;
      const bool chunked =
          http_.header("Transfer-Encoding").equalsIgnoreCase("chunked");
      ClientSource source(*client_);
      const ostium::BodyResult read =
          ostium::readBody(
              source,
              clock_,
              http_.getSize(),
              chunked,
              kBodyLimits,
              &body);
      if (read != ostium::BodyResult::Complete)
      {
        bodyWarning = std::string("; response body ") + ostium::describe(read);
        body.clear();
        client_->stop();
        // A poll fails. An event keeps its status, which already
        // says how the request went.
        if (responseBody != nullptr)
        {
          status = statusFor(read);
        }
      }
      else
      {
        OSTIUM_VERBOSE_LOG(
            "HTTP: response body read successfully; bytes=" +
            std::to_string(body.size()));
      }
    }
    http_.end();
    const bool success = status >= 200 && status < 300;
    log_.write(prefix + (success ? " SUCCESS" : " FAILED") +
               " (status=" + std::to_string(status) + bodyWarning + ")");
    return status;
  }
  bool SerialScanSource::next(ostium::QrScan *scan)
  {
    std::string token;
    for (int waiting = stream_.available(); waiting > 0; --waiting)
    {
      const int c = stream_.read();
      if (c < 0)
        break;
      if (parser_.feed(static_cast<char>(c), &token, log_))
      {
        scan->text = std::move(token);
        scan->decodedAtMs = millis();
        return true;
      }
    }
    return false;
  }
  void WifiLink::begin()
  {
    WiFi.disconnect(true, false);
    delay(200);
    WiFi.mode(WIFI_STA);
    delay(200);
    WiFi.setAutoReconnect(true);
    log_.write(
        "[WiFi] Connecting to SSID " + std::string(ssid_));
    WiFi.begin(ssid_, password_);
    nextAttemptMs_ = millis() + retryMs_;
  }
  void WifiLink::checkInternet()
  {
    if (!connected())
    {
      log_.write(
          "NET FAIL: cannot test internet; Wi-Fi is disconnected");
      return;
    }
    OSTIUM_VERBOSE_LOG(
        "NET: Wi-Fi connected; checking network configuration");
    OSTIUM_VERBOSE_LOG(
        "NET: SSID=" + std::string(WiFi.SSID().c_str()) +
        " RSSI=" + std::to_string(WiFi.RSSI()) + " dBm");
    OSTIUM_VERBOSE_LOG(
        "NET: IP=" +
        std::string(WiFi.localIP().toString().c_str()) +
        " gateway=" +
        std::string(WiFi.gatewayIP().toString().c_str()) +
        " subnet=" +
        std::string(WiFi.subnetMask().toString().c_str()) +
        " DNS=" +
        std::string(WiFi.dnsIP().toString().c_str()));
    // DNS test.
    IPAddress resolved;
    OSTIUM_VERBOSE_LOG("NET: testing DNS resolution for example.com");
    const uint32_t dnsStartedMs = millis();
    if (!WiFi.hostByName("example.com", resolved))
    {
      log_.write(
          "NET FAIL: DNS lookup failed; elapsed=" +
          std::to_string(millis() - dnsStartedMs) + " ms");
      OSTIUM_VERBOSE_LOG(
          "NET FAIL: check DNS configuration or internet access");
      return;
    }
    OSTIUM_VERBOSE_LOG(
        "NET OK: example.com resolved to " +
        std::string(resolved.toString().c_str()));
    OSTIUM_VERBOSE_LOG(
        "NET: DNS lookup duration=" +
        std::to_string(millis() - dnsStartedMs) + " ms");
    // Outbound TCP test. This does not use the backend's credentials
    // or alter the door's lock state.
    WiFiClient testClient;
    testClient.setTimeout(3000);
    OSTIUM_VERBOSE_LOG("NET: testing outbound TCP to example.com:80");
    const uint32_t tcpStartedMs = millis();
    if (!testClient.connect("example.com", 80))
    {
      log_.write(
          "NET FAIL: TCP connection to example.com:80 failed; elapsed=" +
          std::to_string(millis() - tcpStartedMs) + " ms");
      testClient.stop();
      return;
    }
    OSTIUM_VERBOSE_LOG(
        "NET: TCP connection duration=" +
        std::to_string(millis() - tcpStartedMs) + " ms");
    testClient.stop();
    OSTIUM_VERBOSE_LOG(
        "NET OK: DNS and outbound TCP connectivity confirmed");
  }
  void WifiLink::maintain(uint32_t nowMs)
  {
    const bool up = connected();
    // Detect connection state changes.
    const bool changed = up != wasConnected_;
    static uint32_t lastStatusLogMs = 0;
    if (changed)
    {
      if (up)
      {
        log_.write("[WiFi] CONNECTED | IP=" + std::string(WiFi.localIP().toString().c_str()) +
                   " | RSSI=" + std::to_string(WiFi.RSSI()) + " dBm");
        OSTIUM_VERBOSE_LOG(
            "NET: SSID=" +
            std::string(WiFi.SSID().c_str()));
        OSTIUM_VERBOSE_LOG(
            "NET: IP=" +
            std::string(WiFi.localIP().toString().c_str()));
        OSTIUM_VERBOSE_LOG(
            "NET: RSSI=" +
            std::to_string(WiFi.RSSI()) + " dBm");
        OSTIUM_VERBOSE_LOG("====================================");
        checkInternet();
      }
      else
      {
        log_.write(
            "[WiFi] DISCONNECTED");
      }
      wasConnected_ = up;
      lastStatusLogMs = nowMs;
    }
    // One periodic status line, even when verbose logging is disabled.
    const uint32_t intervalMs = up ? 30000 : 5000;
    if (nowMs - lastStatusLogMs >= intervalMs)
    {
      lastStatusLogMs = nowMs;
      std::string status = std::string("[WiFi] ") + wifiStatusName(WiFi.status());
      if (up)
      {
        status += " | IP=" + std::string(WiFi.localIP().toString().c_str()) +
                  " | RSSI=" + std::to_string(WiFi.RSSI()) + " dBm";
      }
      log_.write(status);
    }
  }
} // namespace board