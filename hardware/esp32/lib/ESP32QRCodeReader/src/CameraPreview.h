#pragma once
#include <stddef.h>
#include <stdint.h>

namespace camera_preview
{
    // Call once, before the QR reader starts its capture task.
    bool begin();
    // Called by the existing capture task. Never waits for the HTTP client.
    void publish(const uint8_t *pixels, size_t len, size_t width, size_t height);
}