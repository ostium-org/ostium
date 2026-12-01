#pragma once
// Change this number and rebuild. 44 is the reference configuration.
#ifndef OSTIUM_QR_STAGE
#define OSTIUM_QR_STAGE 50
#endif
// Best camera resolution from stages 44-47: 0=SVGA,1=XGA,2=SXGA,3=UXGA.
#ifndef OSTIUM_QR_BEST_RES
#define OSTIUM_QR_BEST_RES 2
#endif
// Stage 56: bit 0=mild sharp,1=strong sharp,2=Gaussian,3=median,
// 4=2x bicubic,5=adaptive,6=CLAHE,7=transpose retry. Default none.
#ifndef OSTIUM_QR_COMBINED_MASK
#define OSTIUM_QR_COMBINED_MASK 0u
#endif
#if OSTIUM_QR_STAGE < 44 || OSTIUM_QR_STAGE > 56 || OSTIUM_QR_BEST_RES < 0 || OSTIUM_QR_BEST_RES > 3
#error Invalid QR stage or resolution
#endif
#if OSTIUM_QR_STAGE <= 47
#define OSTIUM_QR_RES (OSTIUM_QR_STAGE - 44)
#else
#define OSTIUM_QR_RES OSTIUM_QR_BEST_RES
#endif
#if OSTIUM_QR_RES == 0
#define OSTIUM_QR_FRAME FRAMESIZE_SVGA
#define OSTIUM_QR_W 800
#define OSTIUM_QR_H 600
#elif OSTIUM_QR_RES == 1
#define OSTIUM_QR_FRAME FRAMESIZE_XGA
#define OSTIUM_QR_W 1024
#define OSTIUM_QR_H 768
#elif OSTIUM_QR_RES == 2
#define OSTIUM_QR_FRAME FRAMESIZE_SXGA
#define OSTIUM_QR_W 1280
#define OSTIUM_QR_H 1024
#else
#define OSTIUM_QR_FRAME FRAMESIZE_UXGA
#define OSTIUM_QR_W 1600
#define OSTIUM_QR_H 1200
#endif
#define OSTIUM_QR_STRING_INNER(x) #x
#define OSTIUM_QR_STRING(x) OSTIUM_QR_STRING_INNER(x)
#if OSTIUM_QR_STAGE >= 48 && OSTIUM_QR_STAGE <= 54
#define OSTIUM_QR_FILTER_MASK (1u << (OSTIUM_QR_STAGE - 48))
#elif OSTIUM_QR_STAGE == 56
#define OSTIUM_QR_FILTER_MASK (OSTIUM_QR_COMBINED_MASK & 127u)
#else
#define OSTIUM_QR_FILTER_MASK 0u
#endif
#define OSTIUM_QR_FLIP (OSTIUM_QR_STAGE == 55 || (OSTIUM_QR_STAGE == 56 && (OSTIUM_QR_COMBINED_MASK & 128u)))
