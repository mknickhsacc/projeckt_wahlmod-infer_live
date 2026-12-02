#include "mel_spectrogram.h"

#include <math.h>
#include <string.h>

#include "esp_dsp.h"
#include "esp_heap_caps.h"
#include "esp_log.h"

static const char *TAG = "mel_spectrogram";

/* ---- Internal state ----------------------------------------------------
 * y_cf   : interleaved complex working buffer for the FFT, [re0, im0, re1, im1, ...]
 *          size = MEL_FFT_SIZE * 2 floats, must be 16-byte aligned for esp-dsp.
 * window : Hann window, size = MEL_FFT_SIZE floats.
 * filterbank : triangular mel filters, size = MEL_NUM_FILTERS * MEL_NUM_FFT_BINS,
 *              row m covers filter m, columns are FFT bins 0..MEL_NUM_FFT_BINS-1.
 * power  : one-sided power spectrum of the current frame, size = MEL_NUM_FFT_BINS.
 * ------------------------------------------------------------------------ */
static bool   s_initialized = false;
static float *s_fft_work    = NULL;
static float *s_window      = NULL;
static float *s_filterbank  = NULL;
static float *s_power       = NULL;

/* ---- Mel <-> Hz (HTK / O'Shaughnessy formula) --------------------------- */
static inline float hz_to_mel(float hz)
{
    return 2595.0f * log10f(1.0f + hz / 700.0f);
}

static inline float mel_to_hz(float mel)
{
    return 700.0f * (powf(10.0f, mel / 2595.0f) - 1.0f);
}

/* Build the triangular mel filterbank matrix (MEL_NUM_FILTERS x MEL_NUM_FFT_BINS). */
static void build_mel_filterbank(float *fb)
{
    const int   n_filters = MEL_NUM_FILTERS;
    const int   n_bins    = MEL_NUM_FFT_BINS;
    const float mel_min   = hz_to_mel(MEL_FMIN_HZ);
    const float mel_max   = hz_to_mel(MEL_FMAX_HZ);

    /* n_filters + 2 boundary points, evenly spaced in mel scale */
    float mel_points[MEL_NUM_FILTERS + 2];
    for (int i = 0; i < n_filters + 2; i++) {
        mel_points[i] = mel_min + (mel_max - mel_min) * i / (float)(n_filters + 1);
    }

    /* Convert boundary points to FFT bin indices */
    int bin_points[MEL_NUM_FILTERS + 2];
    for (int i = 0; i < n_filters + 2; i++) {
        float hz = mel_to_hz(mel_points[i]);
        bin_points[i] = (int)floorf((MEL_FFT_SIZE + 1) * hz / (float)M_SAMPLE_RATE);
        if (bin_points[i] > (int)n_bins - 1) {
            bin_points[i] = (int)n_bins - 1;
        }
    }

    memset(fb, 0, sizeof(float) * n_filters * n_bins);

    for (int m = 1; m <= n_filters; m++) {
        int left   = bin_points[m - 1];
        int center = bin_points[m];
        int right  = bin_points[m + 1];

        /* guard against degenerate (zero-width) filters at low bin counts */
        if (left == center) {
            center = left + 1;
        }
        if (center >= right) {
            right = center + 1;
        }

        float *row = &fb[(m - 1) * n_bins];

        for (int k = left; k < center && k < (int)n_bins; k++) {
            if (k >= 0) {
                row[k] = (float)(k - left) / (float)(center - left);
            }
        }
        for (int k = center; k < right && k < (int)n_bins; k++) {
            row[k] = (float)(right - k) / (float)(right - center);
        }
    }
}

/* Read one signed 24-bit little-endian sample starting at byte offset `off`,
 * normalized to the range [-1.0, 1.0). Returns 0.0f if out of bounds. */
static inline float read_sample_24_le(const uint8_t *buf, size_t buffer_size_bytes, size_t sample_index)
{
    size_t off = sample_index * M_SAMPLE_SIZE;
    if (off + M_SAMPLE_SIZE > buffer_size_bytes) {
        return 0.0f; /* zero-pad the tail of the last frame */
    }

    int32_t raw = ((int32_t)buf[off + 2] << 16) | ((int32_t)buf[off + 1] << 8) | (int32_t)buf[off];
    if (raw & 0x00800000) {
        raw |= (int32_t)0xFF000000; /* sign-extend 24 -> 32 bit */
    }
    return (float)raw / 8388608.0f; /* / 2^23 */
}

esp_err_t mel_spectrogram_init(void)
{
    if (s_initialized) {
        return ESP_OK;
    }

    esp_err_t ret = dsps_fft2r_init_fc32(NULL, MEL_FFT_SIZE);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "dsps_fft2r_init_fc32 failed: %d (is CONFIG_DSP_MAX_FFT_SIZE >= %u?)",
                 ret, MEL_FFT_SIZE);
        return ret;
    }

    s_fft_work = (float *)heap_caps_aligned_alloc(16, sizeof(float) * MEL_FFT_SIZE * 2, MALLOC_CAP_8BIT);
    s_window   = (float *)heap_caps_aligned_alloc(16, sizeof(float) * MEL_FFT_SIZE, MALLOC_CAP_8BIT);
    s_filterbank = (float *)heap_caps_malloc(sizeof(float) * MEL_NUM_FILTERS * MEL_NUM_FFT_BINS, MALLOC_CAP_8BIT);
    s_power    = (float *)heap_caps_malloc(sizeof(float) * MEL_NUM_FFT_BINS, MALLOC_CAP_8BIT);

    if (!s_fft_work || !s_window || !s_filterbank || !s_power) {
        ESP_LOGE(TAG, "Allocation failure during mel_spectrogram_init");
        mel_spectrogram_deinit();
        return ESP_ERR_NO_MEM;
    }

    dsps_wind_hann_f32(s_window, MEL_FFT_SIZE);
    build_mel_filterbank(s_filterbank);

    s_initialized = true;
    ESP_LOGI(TAG, "Initialized: fft=%u hop=%u filters=%u bins=%u",
             MEL_FFT_SIZE, MEL_HOP_SIZE, MEL_NUM_FILTERS, MEL_NUM_FFT_BINS);
    return ESP_OK;
}

void mel_spectrogram_deinit(void)
{
    if (s_fft_work)   { heap_caps_free(s_fft_work);   s_fft_work = NULL; }
    if (s_window)     { heap_caps_free(s_window);     s_window = NULL; }
    if (s_filterbank) { heap_caps_free(s_filterbank); s_filterbank = NULL; }
    if (s_power)      { heap_caps_free(s_power);      s_power = NULL; }
    s_initialized = false;
}

int mel_spectrogram_num_frames(size_t buffer_size_bytes)
{
    size_t total_samples = buffer_size_bytes / M_SAMPLE_SIZE;
    if (total_samples < MEL_FFT_SIZE) {
        return 0;
    }
    return (int)((total_samples - MEL_FFT_SIZE) / MEL_HOP_SIZE) + 1;
}

esp_err_t mel_spectrogram_compute(const uint8_t *audio_buffer,
                                   size_t buffer_size_bytes,
                                   float *out_mel_spectrogram,
                                   int *out_num_frames)
{
    if (!s_initialized) {
        ESP_LOGE(TAG, "mel_spectrogram_init() must be called first");
        return ESP_ERR_INVALID_STATE;
    }
    if (!audio_buffer || !out_mel_spectrogram || !out_num_frames) {
        return ESP_ERR_INVALID_ARG;
    }

    int num_frames = mel_spectrogram_num_frames(buffer_size_bytes);
    if (num_frames <= 0) {
        ESP_LOGE(TAG, "Buffer too small for a single %u-sample frame", MEL_FFT_SIZE);
        return ESP_ERR_INVALID_ARG;
    }

//    /* Prefer PSRAM for the (potentially large) output matrix if available. */
//    float *mel_out = (float *)heap_caps_malloc(
//        sizeof(float) * num_frames * MEL_NUM_FILTERS,
//        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
//    if (!mel_out) {
//        mel_out = (float *)heap_caps_malloc(sizeof(float) * num_frames * MEL_NUM_FILTERS, MALLOC_CAP_8BIT);
//    }
//    if (!mel_out) {
//        ESP_LOGE(TAG, "Failed to allocate %d x %u mel output matrix", num_frames, MEL_NUM_FILTERS);
//        return ESP_ERR_NO_MEM;
//    }

    for (int f = 0; f < num_frames; f++) {
        size_t frame_start = (size_t)f * MEL_HOP_SIZE;

        /* Windowed, zero-padded real signal -> interleaved complex input */
        for (unsigned i = 0; i < MEL_FFT_SIZE; i++) {
            float s = read_sample_24_le(audio_buffer, buffer_size_bytes, frame_start + i);
            s_fft_work[2 * i + 0] = s * s_window[i];
            s_fft_work[2 * i + 1] = 0.0f;
        }

        /* FFT (see esp-dsp fft example: fft -> bit reverse -> read out) */
        dsps_fft2r_fc32(s_fft_work, MEL_FFT_SIZE);
        dsps_bit_rev_fc32(s_fft_work, MEL_FFT_SIZE);

        /* One-sided power spectrum, bins 0 .. MEL_FFT_SIZE/2 */
        for (unsigned k = 0; k < MEL_NUM_FFT_BINS; k++) {
            float re = s_fft_work[2 * k + 0];
            float im = s_fft_work[2 * k + 1];
            s_power[k] = re * re + im * im;
        }

        /* Apply mel filterbank: mel_energy[m] = dot(power, filterbank_row_m) */
        float *out_row = &out_mel_spectrogram[f * MEL_NUM_FILTERS];
        for (unsigned m = 0; m < MEL_NUM_FILTERS; m++) {
            float energy = 0.0f;
            dsps_dotprod_f32(s_power, &s_filterbank[m * MEL_NUM_FFT_BINS], &energy, MEL_NUM_FFT_BINS);
            /* log-mel, with a floor to avoid log(0) */
            out_row[m] = 10.0f * log10f(energy + 1e-10f);
        }
    }

    //*out_mel_spectrogram = mel_out;
    *out_num_frames = num_frames;
    return ESP_OK;
}
