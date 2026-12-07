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
//14.11.26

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

//Fixed value to define an aud_buf_num as not initialized
#define BUF_NOT_SET 100

//Last recorded audio buf by mic.c
_Atomic(uint8_t) aud_buf_num = BUF_NOT_SET;
//Signal the inference to run if false
_Atomic(bool) do_block = true;

/**
 * Callback called by mic.c if a full audio buf got recorded
 * @param mic mit_t* that holds the buffer
 * @param buf_num index to access the buf using mic->aud_buf[buf_num]
 */
void set_aud_buf_num(const mic_t* mic, const uint8_t buf_num) {
    //We need two segments to perform inference
    //This gets called each half segment
    //So we skipp the first segment to prevent using uninit mem as first par of the aud buf
    static bool first_run = true;
    if(first_run) {
        first_run = false;
        return;
    }
    //Set the last recorded aud buf for use in inference
    aud_buf_num = buf_num;
    //Start the inference loop
    do_block = false;
}

extern "C" [[noreturn]] void app_main(void) {


    ESP_ERROR_CHECK(nvs_flash_init());
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    ESP_ERROR_CHECK(mel_spectrogram_init());

    init_wifi();

    start_webserver();

    mic_t* mic = mic_init();
    //Will be called to provide a newly recorded aud buf
    mic->segment_finished_callback = set_aud_buf_num;

    //Start audio recording, data provided using segment_finished_callback
    mic_start_recording(mic);

    //Each two segments of recorded audio get processed in to on mel spectrum stored in this buf
    //*2 -> two segments of audio per inference for 50% overlap
    int num_frames = mel_spectrogram_num_frames(M_SINGLE_BUF_SIZE * 2);
    float* mel_buf = (float*) malloc(sizeof(float) * num_frames * MEL_NUM_FILTERS);

    //Load used tensorflow components
    static tflite::MicroMutableOpResolver<8> resolver;
    resolver.AddConv2D();
    resolver.AddMaxPool2D();
    resolver.AddShape();
    resolver.AddStridedSlice();
    resolver.AddPack();
    resolver.AddReshape();
    resolver.AddFullyConnected();
    resolver.AddSoftmax();


    //Tensorflow model location
    std::string modle_path = "/mnt/my_model.tflite";

    //Mount nvs and load the model, (NULL, 0) allocates a new buf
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

    //Used for measuring the time an operation took
    //uint64_t time = esp_timer_get_time();
    //measure_stop("Measuring time took", time);

    //We're copying 2 segments returned by segment_finished_callback in to one aud buf for a 50% overlap for inference
    auto* sample_buf = static_cast<uint8_t *>(malloc(M_SINGLE_BUF_SIZE * 2));
    if(!sample_buf)
        ESP_LOGE(TAG, "Can't alloc current_aud_buf");

    while(true) {

        //Wait for the next aud segment to arrive
        //do_block will be set to false by segment_finished_callback
        while(do_block)
            vTaskDelay(1);

        //segment_finished_callback tells us the number of the current audio buf
        //we also need the number of the aud buf before the current to copy two buf in to one bigger buf for 50% overlap
        const uint8_t first_buf_num = aud_buf_num ? aud_buf_num -1 : M_NUMBER_OF_RECORDING_SEGMENTS-1;
        //Copy the aud buf before the last recorded to the first half of or infer buf
        memcpy(
            sample_buf,
            mic->aud_buf[first_buf_num],
            M_SINGLE_BUF_SIZE
        );
        //Copy the last recorded aud buf to the second half
        memcpy(
            sample_buf + M_SINGLE_BUF_SIZE,
            mic->aud_buf[aud_buf_num],
            M_SINGLE_BUF_SIZE
        );


        //time = esp_timer_get_time();
        //Compute the mel spec from the aud buf containing two segments
        mel_spectrogram_compute(sample_buf, M_SINGLE_BUF_SIZE*2, mel_buf, &num_frames);
        //measure_stop("Mel took", time);

       //printf("First spec dat: [%.2f, %.2f, %.2f, %.2f, %.2f, %.2f, %.2f, %.2f]\n", mel_buf[0], mel_buf[1], mel_buf[2], mel_buf[3], mel_buf[4], mel_buf[5], mel_buf[6], mel_buf[7]);

        //time = esp_timer_get_time();
        //Copy the generated mel buf to the inference buf (todo: skip mel buf to reduce time/mem)
        memcpy(input->data.f, mel_buf, input->bytes);
        //measure_stop("Copy to tf took", time);
        //printf("Copied %zu from mel buf to in byte\n", input->bytes);

        //time = esp_timer_get_time();
        //Start inference on the mel buf
        if(interpreter.Invoke() != kTfLiteOk) {
            ESP_LOGE(TAG, "interpreter.Invoke() failed");
            do_block = true;
            continue;
        }
        //measure_stop("TF invoke took", time);

        //Print results
        TfLiteTensor* tf_out = interpreter.output(0);
        int n_classes = tf_out->bytes / sizeof(float);
        for (int i = 0; i < n_classes; i++) {
            const char* clabel = NULL;
            if(i >= 0 && i < sizeof(label))
                clabel = label[i];
            printf("class %d/%s: %.4f\n", i, clabel, tf_out->data.f[i]);
        }
        fflush(stdout);

        //Wait for the next inference
        do_block = true;
    }
}
