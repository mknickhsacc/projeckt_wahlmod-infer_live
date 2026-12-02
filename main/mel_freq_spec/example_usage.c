#include "esp_log.h"
#include "mel_spectrogram.h"

static const char *TAG = "example";

/* Assume `audio_buf` is your M_SINGLE_BUF_SIZE-byte buffer, already filled
 * with 10 s of signed 24-bit little-endian PCM at 22050 Hz. */
extern uint8_t audio_buf[M_SINGLE_BUF_SIZE];

void app_main(void)
{
    ESP_ERROR_CHECK(mel_spectrogram_init());

    float *mel = NULL;
    int num_frames = 0;

    esp_err_t err = mel_spectrogram_compute(audio_buf, M_SINGLE_BUF_SIZE, &mel, &num_frames);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "mel_spectrogram_compute failed: %s", esp_err_to_name(err));
        return;
    }

    ESP_LOGI(TAG, "Got %d frames x %u mel bands", num_frames, MEL_NUM_FILTERS);

    /* mel[f * MEL_NUM_FILTERS + m] = log-mel energy of frame f, band m */
    for (int f = 0; f < 3 && f < num_frames; f++) {
        char line[256];
        int pos = 0;
        for (unsigned m = 0; m < MEL_NUM_FILTERS; m++) {
            pos += snprintf(line + pos, sizeof(line) - pos, "%6.1f ", mel[f * MEL_NUM_FILTERS + m]);
        }
        ESP_LOGI(TAG, "frame %d: %s", f, line);
    }

    free(mel);
    mel_spectrogram_deinit();
}
