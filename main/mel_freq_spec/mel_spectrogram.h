#pragma once

#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#include "../mic/mic.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------------
 * Audio buffer format, as given by the caller
 * ------------------------------------------------------------------------ */
//#define M_SAMPLE_RATE       22050u                  /* Hz                     */
//#define M_SAMPLE_SIZE       3u                       /* bytes/sample (24-bit) */
//#define M_TIME_SEC          10u                      /* seconds                */
//#define M_SINGLE_BUF_SIZE   (M_SAMPLE_RATE * M_SAMPLE_SIZE * M_TIME_SEC)

/* ------------------------------------------------------------------------
 * Mel-spectrogram analysis parameters
 * ------------------------------------------------------------------------ */
#define MEL_FFT_SIZE        1024u                    /* samples/frame, power of 2 */
#define MEL_HOP_SIZE        512u                     /* samples between frames (50% overlap) */
#define MEL_NUM_FILTERS     40u                      /* number of mel bands (output bins) */
#define MEL_FMIN_HZ         0.0f
#define MEL_FMAX_HZ         (M_SAMPLE_RATE / 2.0f)   /* Nyquist */
#define MEL_NUM_FFT_BINS    (MEL_FFT_SIZE / 2u + 1u) /* one-sided spectrum bins (0 .. Nyquist) */

/**
 * @brief One-time setup: inits the esp-dsp FFT tables, generates the
 *        analysis window and builds the mel filterbank matrix.
 *        Call once (e.g. from app_main()) before mel_spectrogram_compute().
 *
 * NOTE: requires CONFIG_DSP_MAX_FFT_SIZE >= MEL_FFT_SIZE in menuconfig
 *       (Component config -> ESP-DSP -> Max FFT size).
 */
esp_err_t mel_spectrogram_init(void);

/** @brief Free all resources allocated by mel_spectrogram_init(). */
void mel_spectrogram_deinit(void);

/**
 * @brief Number of analysis frames a buffer of the given size will produce.
 *        Returns 0 if the buffer is too small for a single frame.
 */
int mel_spectrogram_num_frames(size_t buffer_size_bytes);

/**
 * @brief Compute a log-mel spectrogram from a raw 24-bit PCM audio buffer.
 *
 * @param audio_buffer          Signed 24-bit little-endian PCM, mono.
 * @param buffer_size_bytes     Size of audio_buffer in bytes (e.g. M_SINGLE_BUF_SIZE).
 * @param out_mel_spectrogram   On success, receives a heap buffer laid out as
 *                              [num_frames][MEL_NUM_FILTERS] floats (row-major,
 *                              log-mel energies in dB-like units). Caller owns
 *                              it and must free() it (heap_caps_free is fine too).
 * @param out_num_frames        On success, receives the number of analysis frames.
 *
 * @return ESP_OK on success, ESP_ERR_INVALID_STATE if mel_spectrogram_init()
 *         was not called, ESP_ERR_INVALID_ARG if the buffer is too small,
 *         ESP_ERR_NO_MEM on allocation failure.
 */
esp_err_t mel_spectrogram_compute(const uint8_t *audio_buffer,
                                   size_t buffer_size_bytes,
                                   float *out_mel_spectrogram,
                                   int *out_num_frames);

#ifdef __cplusplus
}
#endif
