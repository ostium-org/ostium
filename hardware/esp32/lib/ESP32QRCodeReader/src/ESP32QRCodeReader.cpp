#include "ESP32QRCodeReader.h"

#include "quirc/quirc.h"
#include "Arduino.h"
#include "QrExperiment.h"
#include "QrFilters.h"
#include <esp_heap_caps.h>

// DEBUG Preview
#ifdef OSTIUM_CAMERA_PREVIEW
#include "CameraPreview.h"
#endif

ESP32QRCodeReader::ESP32QRCodeReader() : ESP32QRCodeReader(CAMERA_MODEL_AI_THINKER, FRAMESIZE_QVGA)
{
}

ESP32QRCodeReader::ESP32QRCodeReader(framesize_t frameSize) : ESP32QRCodeReader(CAMERA_MODEL_AI_THINKER, frameSize)
{
}

ESP32QRCodeReader::ESP32QRCodeReader(CameraPins pins) : ESP32QRCodeReader(pins, FRAMESIZE_QVGA)
{
}

ESP32QRCodeReader::ESP32QRCodeReader(CameraPins pins, framesize_t frameSize) : pins(pins), frameSize(frameSize)
{
  qrCodeQueue = xQueueCreate(10, sizeof(struct QRCodeData));
}

ESP32QRCodeReader::~ESP32QRCodeReader()
{
  end();
}

QRCodeReaderSetupErr ESP32QRCodeReader::setup()
{
  if (!psramFound())
  {
    return SETUP_NO_PSRAM_ERROR;
  }

  cameraConfig.ledc_channel = LEDC_CHANNEL_0;
  cameraConfig.ledc_timer = LEDC_TIMER_0;
  cameraConfig.pin_d0 = pins.Y2_GPIO_NUM;
  cameraConfig.pin_d1 = pins.Y3_GPIO_NUM;
  cameraConfig.pin_d2 = pins.Y4_GPIO_NUM;
  cameraConfig.pin_d3 = pins.Y5_GPIO_NUM;
  cameraConfig.pin_d4 = pins.Y6_GPIO_NUM;
  cameraConfig.pin_d5 = pins.Y7_GPIO_NUM;
  cameraConfig.pin_d6 = pins.Y8_GPIO_NUM;
  cameraConfig.pin_d7 = pins.Y9_GPIO_NUM;
  cameraConfig.pin_xclk = pins.XCLK_GPIO_NUM;
  cameraConfig.pin_pclk = pins.PCLK_GPIO_NUM;
  cameraConfig.pin_vsync = pins.VSYNC_GPIO_NUM;
  cameraConfig.pin_href = pins.HREF_GPIO_NUM;
  cameraConfig.pin_sscb_sda = pins.SIOD_GPIO_NUM;
  cameraConfig.pin_sscb_scl = pins.SIOC_GPIO_NUM;
  cameraConfig.pin_pwdn = pins.PWDN_GPIO_NUM;
  cameraConfig.pin_reset = pins.RESET_GPIO_NUM;
  cameraConfig.xclk_freq_hz = 8000000;
  cameraConfig.pixel_format = PIXFORMAT_GRAYSCALE;

  // cameraConfig.frame_size = FRAMESIZE_VGA;
  cameraConfig.frame_size = frameSize;
  cameraConfig.jpeg_quality = 15;
  cameraConfig.fb_count = 1;

#if defined(CAMERA_MODEL_ESP_EYE)
  pinMode(13, INPUT_PULLUP);
  // pinMode(14, INPUT_PULLUP); Removed for the LockController
#endif

  // camera init
  esp_err_t err = esp_camera_init(&cameraConfig);
  if (err != ESP_OK)
  {
    return SETUP_CAMERA_INIT_ERROR;
  }
  return SETUP_OK;
}

void dumpData(const struct quirc_data *data)
{
  Serial.printf("Version: %d\n", data->version);
  Serial.printf("ECC level: %c\n", "MLHQ"[data->ecc_level]);
  Serial.printf("Mask: %d\n", data->mask);
  Serial.printf("Length: %d\n", data->payload_len);
  Serial.printf("Payload: %s\n", data->payload);
}

void qrCodeDetectTask(void *taskData)
{
  ESP32QRCodeReader *self = (ESP32QRCodeReader *)taskData;
  camera_config_t camera_config = self->cameraConfig;
  if (camera_config.frame_size > FRAMESIZE_UXGA)
  {
    if (self->debug)
    {
      Serial.println("Camera Size err");
    }
    vTaskDelete(NULL);
    return;
  }

  struct quirc *q = NULL;
  uint8_t *image = NULL;
  camera_fb_t *fb = NULL;

  struct quirc *upscaled = NULL;
  bool upscaleUnavailable = false;
  unsigned frameIndex = 0;
  int old_width = 0, old_height = 0;

  if (self->debug)
  {
    Serial.printf("begin to qr_recoginze\r\n");
  }
  q = quirc_new();
  if (q == NULL)
  {
    if (self->debug)
    {
      Serial.print("can't create quirc object\r\n");
    }
    vTaskDelete(NULL);
    return;
  }

  while (true)
  {

    if (self->debug)
    {
      Serial.printf("alloc qr heap: %u\r\n", xPortGetFreeHeapSize());
      Serial.printf("uxHighWaterMark = %d\r\n", uxTaskGetStackHighWaterMark(NULL));
      Serial.print("begin camera get fb\r\n");
    }
    vTaskDelay(100 / portTICK_PERIOD_MS);

    fb = esp_camera_fb_get();
    if (!fb)
    {
      if (self->debug)
      {
        Serial.println("Camera capture failed");
      }
      continue;
    }

    const int w = fb->width, h = fb->height;
    if (fb->format != PIXFORMAT_GRAYSCALE || w <= 0 || h <= 0 || fb->len != size_t(w)*h) {
      Serial.println("[QR] Unexpected grayscale frame layout");
      esp_camera_fb_return(fb);
      continue;
    }
    if (old_width != w || old_height != h) {
      if (quirc_resize(q, w, h) < 0) {
        Serial.println("[QR] Recognizer allocation failed");
        esp_camera_fb_return(fb);
        continue;
      }
      old_width=w; old_height=h;
      Serial.printf("[QR] Frame %dx%d; free PSRAM %u bytes\n",w,h,(unsigned)ESP.getFreePsram());
    }
#ifdef OSTIUM_CAMERA_PREVIEW
    camera_preview::publish(fb->buf, fb->len, w, h);
#endif
    int mode = qr_filters::nextMode(OSTIUM_QR_FILTER_MASK, frameIndex++);
    struct quirc *active = q;
    if (mode == 5) {
      // Keep normal and enlarged recognizers separate; never churn PSRAM per frame.
      if (!upscaled && !upscaleUnavailable) {
        // Leave at least 512 KiB free PSRAM; contiguous allocation can still fail.
        const size_t needed = size_t(w)*h*4;
        if (heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) >= needed &&
            ESP.getFreePsram() >= needed + 512u*1024u) {
          upscaled = quirc_new();
          if (upscaled && quirc_resize(upscaled,w*2,h*2)<0) { quirc_destroy(upscaled); upscaled=NULL; }
        }
        if (!upscaled) { upscaleUnavailable=true; Serial.println("[QR] Bicubic skipped: insufficient PSRAM; raw fallback"); }
      }
      if (upscaled && quirc_resize(upscaled,w*2,h*2)==0) active=upscaled;
      else mode=0;
    }
    image = quirc_begin(active,NULL,NULL);
    if (!qr_filters::apply(mode,fb->buf,image,w,h)) {
      Serial.println("[QR] Filter allocation failed; raw fallback");
      mode=0; active=q; image=quirc_begin(q,NULL,NULL);
      memcpy(image,fb->buf,fb->len);
    }
    const uint32_t decodeStart=millis();
    quirc_end(active);
    if (self->debug) Serial.printf("[QR] mode=%d identify=%lu ms\n",mode,(unsigned long)(millis()-decodeStart));

    if (self->debug)
    {
      Serial.printf("quirc_end\r\n");
    }
    int count = quirc_count(active);
    if (count == 0)
    {
      if (self->debug)
      {
        Serial.printf("Error: not a valid qrcode\n");
      }
      esp_camera_fb_return(fb);
      fb = NULL;
      image = NULL;
      continue;
    }

    for (int i = 0; i < count; i++)
    {
      struct quirc_code code;
      struct quirc_data data;
      quirc_decode_error_t err;

      quirc_extract(active, i, &code);
      err = quirc_decode(&code, &data);
#if OSTIUM_QR_FLIP
      if (err == QUIRC_ERROR_DATA_ECC || err == QUIRC_ERROR_FORMAT_ECC) {
        // This bundled quirc lacks quirc_flip(): transpose its packed matrix.
        if (code.size > 0 && code.size <= 177) {
          for(int y=0;y<code.size;++y) for(int x=y+1;x<code.size;++x) {
            int a=y*code.size+x,b=x*code.size+y;
            bool av=(code.cell_bitmap[a>>3]>>(a&7))&1;
            bool bv=(code.cell_bitmap[b>>3]>>(b&7))&1;
            if(av!=bv){code.cell_bitmap[a>>3]^=1u<<(a&7);code.cell_bitmap[b>>3]^=1u<<(b&7);}
          }
          err=quirc_decode(&code,&data);
          if (!err && self->debug) Serial.println("[QR] Transpose retry succeeded");
        }
      }
#endif
      if (!err && (data.payload_len < 0 || size_t(data.payload_len) >= sizeof(QRCodeData::payload)))
        err = QUIRC_ERROR_DATA_OVERFLOW;

      // Initialize the QR result and record its decoding time.
      struct QRCodeData qrCodeData = {};
      qrCodeData.decodedAtMs = millis();

      if (err)
      {
        const char *error = quirc_strerror(err);
        int len = strlen(error);
        if (self->debug)
        {
          Serial.printf("Decoding FAILED: %s\n", error);
        }
        for (int i = 0; i < len; i++)
        {
          qrCodeData.payload[i] = error[i];
        }
        qrCodeData.valid = false;
        qrCodeData.payload[len] = '\0';
        qrCodeData.payloadLen = len;
      }
      else
      {
        if (self->debug)
        {
          Serial.printf("Decoding successful:\n");
          dumpData(&data);
        }

        qrCodeData.dataType = data.data_type;
        for (int i = 0; i < data.payload_len; i++)
        {
          qrCodeData.payload[i] = data.payload[i];
        }
        qrCodeData.valid = true;
        qrCodeData.payload[data.payload_len] = '\0';
        qrCodeData.payloadLen = data.payload_len;
      }
      xQueueSend(self->qrCodeQueue, &qrCodeData, (TickType_t)0);

      if (self->debug)
      {
        Serial.println();
      }
    }

    // Serial.printf("finish recoginize\r\n");
    esp_camera_fb_return(fb);
    fb = NULL;
    image = NULL;
  }
  if (upscaled) quirc_destroy(upscaled);
  quirc_destroy(q);
  vTaskDelete(NULL);
}

void ESP32QRCodeReader::begin()
{
  beginOnCore(0);
}

void ESP32QRCodeReader::beginOnCore(BaseType_t core)
{
  if (!begun)
  {
    xTaskCreatePinnedToCore(qrCodeDetectTask, "qrCodeDetectTask", QR_CODE_READER_STACK_SIZE, this, QR_CODE_READER_TASK_PRIORITY, &qrCodeTaskHandler, core);
    begun = true;
  }
}

bool ESP32QRCodeReader::receiveQrCode(struct QRCodeData *qrCodeData, long timeoutMs)
{
  return xQueueReceive(qrCodeQueue, qrCodeData, (TickType_t)pdMS_TO_TICKS(timeoutMs)) != 0;
}

void ESP32QRCodeReader::end()
{
  if (begun)
  {
    TaskHandle_t tmpTask = qrCodeTaskHandler;
    if (qrCodeTaskHandler != NULL)
    {
      qrCodeTaskHandler = NULL;
      vTaskDelete(tmpTask);
    }
  }
  begun = false;
}

void ESP32QRCodeReader::setDebug(bool on)
{
  debug = on;
}
