#include <stdio.h>
#include <sys/unistd.h>

#include "esp_err.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "nvs_flash.h"
#include "driver/uart.h"
#include "esp_timer.h"


#include "mel_freq_spec/mel_spectrogram.h"
#include "wifi/wifi.h"

///home/as/tools/esp-idf/v6.0.1/esp-idf/export.sh

//https://www.foresthub.ai/resources/guides/how-to-run-tensorflow-lite-on-esp32

extern "C" {
#include <http/http.h>
#include "nvs/nvs.h"
}

#include "tensorflow/lite/micro/micro_interpreter.h"
#include "tensorflow/lite/micro/micro_mutable_op_resolver.h"
#include "tensorflow/lite/schema/schema_generated.h"

constexpr int kTensorArenaSize = 163840;  // 160 KB — adjust per model
alignas(16) uint8_t tensor_arena[kTensorArenaSize];

static const char* TAG = "infer";

const char* label[] = {"an", "aus", "kalt", "other", "warm", "wasser"};

void measure_stop(const char* msg, uint64_t time) {
    printf("%s %llu\n", msg, (esp_timer_get_time() - time) / 1000);
}

extern "C" [[noreturn]] void app_main(void) {


    ESP_ERROR_CHECK(nvs_flash_init());
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    ESP_ERROR_CHECK(mel_spectrogram_init());

    init_wifi();

    start_webserver();

    mic_t* mic = mic_init();
    mic->segment_finished_callback = set_aud_buf;

    mic_start_recording(mic);

    int num_frames = mel_spectrogram_num_frames(M_SINGLE_BUF_SIZE);
    float* mel_buf = (float*) malloc(sizeof(float) * num_frames * MEL_NUM_FILTERS);

    static tflite::MicroMutableOpResolver<8> resolver;
    resolver.AddConv2D();
    resolver.AddMaxPool2D();
    resolver.AddShape();
    resolver.AddStridedSlice();
    resolver.AddPack();
    resolver.AddReshape();
    resolver.AddFullyConnected();
    resolver.AddSoftmax();


    std::string modle_path = "/mnt/my_model.tflite";

    mount();
    const char* model_buf = get_file(modle_path.c_str(), NULL, 0);
    umount();
    const tflite::Model* model = tflite::GetModel(model_buf);
    tflite::MicroInterpreter interpreter(model, resolver, tensor_arena, kTensorArenaSize);
    if(interpreter.AllocateTensors() != kTfLiteOk) {
        ESP_LOGE(TAG, "Can't allocate tensors, kTensorArenaSize to small %d", kTensorArenaSize);
    }

    TfLiteTensor* input = interpreter.input(0);
    printf("Input type: %d, bytes: %zu\n", input->type, input->bytes);
    if (input->type != kTfLiteFloat32) {
        ESP_LOGE(TAG, "Input is not float32, type: %d", input->type);
    }


    if (model->version() != TFLITE_SCHEMA_VERSION) {
        ESP_LOGE(TAG, "schema mismatch");
    }


    uint64_t time = esp_timer_get_time();
    measure_stop("Measuring time took", time);


    printf("Press enter\n");
    while(true) {
        int c = getchar();
        /*
        if (c != EOF) {
            if(c == '\n' || c == '\r') {
                printf("Starting recording\n");
                fflush(stdout);
                mic_start_recording(mic);
                vTaskDelay(2200 / portTICK_PERIOD_MS);
                aud_buf_info_t aud_buf = mic_stop_recording(mic);
                printf("Stopped recording, processing mel data\n");
                time = esp_timer_get_time();
                mel_spectrogram_compute(aud_buf.aud_buf, aud_buf.aud_buf_size, mel_buf, &num_frames);
                measure_stop("Mel took", time);
                printf("First spec dat: [%.2f, %.2f, %.2f, %.2f, %.2f, %.2f, %.2f, %.2f]\n", mel_buf[0], mel_buf[1], mel_buf[2], mel_buf[3], mel_buf[4], mel_buf[5], mel_buf[6], mel_buf[7]);

                time = esp_timer_get_time();
                memcpy(input->data.f, mel_buf, input->bytes);
                measure_stop("Copy to tf took", time);

                time = esp_timer_get_time();
                if(interpreter.Invoke() != kTfLiteOk) {
                    ESP_LOGE(TAG, "interpreter.Invoke() failed");
                    continue;
                }
                measure_stop("TF invoke took", time);

                TfLiteTensor* tf_out = interpreter.output(0);
                int n_classes = tf_out->bytes / sizeof(float);
                for (int i = 0; i < n_classes; i++) {
                    const char* clabel = NULL;
                    if(i >= 0 && i < sizeof(label))
                        clabel = label[i];
                    printf("class %d/%s: %.4f\n", i, clabel, tf_out->data.f[i]);
                }

            }
        }
        */
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}
