#include "CameraPreview.h"
#include "QrExperiment.h"

#ifdef OSTIUM_CAMERA_PREVIEW
#include <Arduino.h>
#include <esp_http_server.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <cstring>
#include <cstdio>

namespace camera_preview
{
    namespace
    {
        constexpr size_t kCapacity = size_t(OSTIUM_QR_W) * OSTIUM_QR_H;
        constexpr uint16_t kPort = 8080;
        uint8_t *snapshot = nullptr;
        SemaphoreHandle_t guard = nullptr;
        httpd_handle_t server = nullptr;
        bool wanted = false;
        bool ready = false;
        size_t frameWidth = 0, frameHeight = 0;

        const char kPage[] = R"HTML(<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<title>Ostium camera preview</title>
<style>body{font:16px system-ui;background:#181818;color:#eee;margin:24px}button{font:inherit;margin:0 8px 8px 0;padding:8px 12px}canvas{display:block;image-rendering:pixelated;background:#333;margin-top:12px}p{color:#bbb}#view{overflow:auto;max-width:100%}</style></head>
<body><h2>Ostium camera preview</h2><p>Raw grayscale frames before QR decoding. Test credentials only.</p>
<button id="pause">Pause</button><button id="save" disabled>Save PNG</button><button id="zoom">2x zoom</button>
<p id="status">Waiting for frame...</p><div id="view"><canvas id="camera" width="1" height="1"></canvas></div>
<script>
const c=document.getElementById('camera'), ctx=c.getContext('2d'), status=document.getElementById('status');
const pause=document.getElementById('pause'), save=document.getElementById('save'), zoom=document.getElementById('zoom');
let paused=false, scale=1, count=0;
function size(){c.style.width=(c.width*scale)+'px';c.style.height=(c.height*scale)+'px';}
pause.onclick=()=>{paused=!paused;pause.textContent=paused?'Resume':'Pause';};
zoom.onclick=()=>{scale=scale===1?2:1;size();zoom.textContent=scale===1?'2x zoom':'1x zoom';};
save.onclick=()=>{c.toBlob(blob=>{if(!blob)return;const a=document.createElement('a');const u=URL.createObjectURL(blob);a.href=u;a.download='ostium-frame-'+Date.now()+'.png';a.click();setTimeout(()=>URL.revokeObjectURL(u),1000);},'image/png');};
async function update(){
 if(!paused){try{
  const r=await fetch('/frame',{cache:'no-store'});if(!r.ok)throw Error('HTTP '+r.status);
  const w=Number(r.headers.get('X-Frame-Width')),h=Number(r.headers.get('X-Frame-Height'));
  const gray=new Uint8Array(await r.arrayBuffer());
  if(!w||!h||gray.length!==w*h)throw Error('Invalid frame size');
  if(!paused){if(c.width!==w||c.height!==h){c.width=w;c.height=h;size();}
   const im=ctx.createImageData(w,h);for(let i=0,j=0;i<gray.length;i++,j+=4){im.data[j]=im.data[j+1]=im.data[j+2]=gray[i];im.data[j+3]=255;}
   ctx.putImageData(im,0,0);save.disabled=false;status.textContent=w+' x '+h+' | Frame '+(++count)+' | '+new Date().toLocaleTimeString();}
 }catch(e){status.textContent='Waiting for camera: '+e.message;}}
 setTimeout(update,500);
}update();
</script></body></html>)HTML";

        esp_err_t indexHandler(httpd_req_t *req)
        {
            httpd_resp_set_type(req, "text/html; charset=utf-8");
            httpd_resp_set_hdr(req, "Cache-Control", "no-store");
            return httpd_resp_send(req, kPage, HTTPD_RESP_USE_STRLEN);
        }

        esp_err_t unavailable(httpd_req_t *req)
        {
            httpd_resp_set_status(req, "503 Service Unavailable");
            httpd_resp_set_hdr(req, "Cache-Control", "no-store");
            return httpd_resp_sendstr(req, "No fresh frame yet");
        }

        esp_err_t frameHandler(httpd_req_t *req)
        {
            if (xSemaphoreTake(guard, pdMS_TO_TICKS(50)) != pdTRUE)
                return unavailable(req);
            wanted = true;
            ready = false;
            xSemaphoreGive(guard);
            // HTTP server runs in its own task. Waiting here does not block QR capture.
            const uint32_t started = millis();
            while (uint32_t(millis() - started) < 2500u)
            {
                if (xSemaphoreTake(guard, pdMS_TO_TICKS(20)) == pdTRUE)
                {
                    if (ready)
                    {
                        char width[16], height[16];
                        snprintf(width, sizeof(width), "%u", static_cast<unsigned>(frameWidth));
                        snprintf(height, sizeof(height), "%u", static_cast<unsigned>(frameHeight));
                        httpd_resp_set_type(req, "application/octet-stream");
                        httpd_resp_set_hdr(req, "Cache-Control", "no-store");
                        httpd_resp_set_hdr(req, "X-Frame-Width", width);
                        httpd_resp_set_hdr(req, "X-Frame-Height", height);
                        // Keep snapshot stable until sent. Producer skips rather than waits.
                        esp_err_t result = httpd_resp_send(req, reinterpret_cast<const char *>(snapshot), frameWidth * frameHeight);
                        ready = false;
                        xSemaphoreGive(guard);
                        return result;
                    }
                    xSemaphoreGive(guard);
                }
                vTaskDelay(pdMS_TO_TICKS(20));
            }
            if (xSemaphoreTake(guard, pdMS_TO_TICKS(50)) == pdTRUE)
            {
                wanted = false;
                ready = false;
                xSemaphoreGive(guard);
            }
            return unavailable(req);
        }

        void cleanup()
        {
            if (server)
            {
                httpd_stop(server);
                server = nullptr;
            }
            if (guard)
            {
                vSemaphoreDelete(guard);
                guard = nullptr;
            }
            if (snapshot)
            {
                heap_caps_free(snapshot);
                snapshot = nullptr;
            }
        }
    } // namespace

    bool begin()
    {
        if (server)
            return true;
        snapshot = static_cast<uint8_t *>(heap_caps_malloc(kCapacity, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        guard = xSemaphoreCreateMutex();
        if (!snapshot || !guard)
        {
            cleanup();
            Serial.println("[PREVIEW] Buffer allocation failed; preview disabled");
            return false;
        }
        httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
        cfg.server_port = kPort;
        cfg.ctrl_port = 32769;
        cfg.max_open_sockets = 2;
        cfg.lru_purge_enable = true;
        cfg.recv_wait_timeout = 2;
        cfg.send_wait_timeout = 2;
        if (httpd_start(&server, &cfg) != ESP_OK)
        {
            cleanup();
            Serial.println("[PREVIEW] Server start failed");
            return false;
        }
        httpd_uri_t page = {};
        page.uri = "/";
        page.method = HTTP_GET;
        page.handler = indexHandler;
        httpd_uri_t frame = {};
        frame.uri = "/frame";
        frame.method = HTTP_GET;
        frame.handler = frameHandler;
        if (httpd_register_uri_handler(server, &page) != ESP_OK || httpd_register_uri_handler(server, &frame) != ESP_OK)
        {
            cleanup();
            Serial.println("[PREVIEW] Route registration failed");
            return false;
        }
        Serial.println("[PREVIEW] Camera preview available on port 8080 (use WiFi IP)");
        return true;
    }

    void publish(const uint8_t *pixels, size_t len, size_t width, size_t height)
    {
        if (!guard || !pixels || !width || !height || width > OSTIUM_QR_W || height > OSTIUM_QR_H || len != width * height || len > kCapacity)
            return;
        if (xSemaphoreTake(guard, 0) != pdTRUE)
            return;
        if (wanted)
        {
            memcpy(snapshot, pixels, len);
            frameWidth = width;
            frameHeight = height;
            ready = true;
            wanted = false;
        }
        xSemaphoreGive(guard);
    }
} // namespace camera_preview
#else
namespace camera_preview
{
    bool begin() { return false; }
    void publish(const uint8_t *, size_t, size_t, size_t) {}
}
#endif