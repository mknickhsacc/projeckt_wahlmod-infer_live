//
// Created by as on 2026-06-16.
//

#include "mic.h"

#include <esp_err.h>
#include <esp_log.h>
#include <stddef.h>
#include <driver/i2s_common.h>
#include <driver/i2s_std.h>
#include <sys/types.h>


static const char *TAG = "mic";

static void i2s_read_task(void *args);


/**
 * Inits a i2s microphone
 * @return mic_t* heap allocated struct that represents the microphone
 */
mic_t* mic_init() {

    //Create the mic_t struct
    mic_t* mic = malloc(sizeof(mic_t));
    if (mic == nullptr)
        ESP_LOGE(TAG, "Can't alloc mic_t buf");
    memset(mic, 0, sizeof(mic_t));

    //Allocate a buf for recorded audio with max size M_SINGLE_BUF_SIZE, and length in seconds M_TIME_SEC
    for(uint8_t c = 0; c<M_NUMBER_OF_RECORDING_SEGMENTS; c++) {
        mic->aud_buf[c] = malloc(M_SINGLE_BUF_SIZE);
        if (mic->aud_buf[c] == nullptr)
            ESP_LOGE(TAG, "Can't alloc mic->aud_buf[%d]", c);
        else
            memset(mic->aud_buf[c], 0, M_SINGLE_BUF_SIZE);
    }

    //Allocate two callback buffers
    //They will return M_NUMBER_OF_SEGMENTS_IN_CALLBACK in one buffer to a callback func
    //One buffer gets written, one gets returned
    for(uint8_t c = 0; c<2; c++) {
        mic->callback_aud_buf[c] = malloc(M_SINGLE_BUF_SIZE * M_NUMBER_OF_SEGMENTS_IN_CALLBACK);
        if(!mic->callback_aud_buf[c])
            ESP_LOGE(TAG, "Can't alloc mic->segment_finished_callback_aud_buf[%hhu]", c);
    }

    //Init the i2s connection
    const i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO,I2S_ROLE_MASTER);
    ESP_ERROR_CHECK(i2s_new_channel(&chan_cfg, nullptr, &mic->chan));
    i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(M_SAMPLE_RATE),
        .slot_cfg = I2S_STD_MSB_SLOT_DEFAULT_CONFIG(
            //Sample size is in bit here, so we're multiplying the byte size by 8
            M_SAMPLE_SIZE*8,
            I2S_SLOT_MODE_MONO),
        .gpio_cfg = {
            .ws = GPIO_NUM_10,
            .din = GPIO_NUM_11,
            .bclk = GPIO_NUM_12,
            .dout = I2S_GPIO_UNUSED,
            .mclk = I2S_GPIO_UNUSED,
            .invert_flags = {
                .ws_inv = false,
                .bclk_inv = false,
                .mclk_inv = false
            }
        }
    };

    std_cfg.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_384;

    //Init the is2 channel
    ESP_ERROR_CHECK(i2s_channel_init_std_mode(mic->chan, &std_cfg));

    //Start the task that reads the mic/writes the buffers
    xTaskCreate(i2s_read_task, "i2s_read_task", 8192, mic, 20, &mic->i2s_task);

    return mic;
}

/**
 * Signals the i2s task to start recording audio in to mic_t.aud_buf
 * @param mic init mic that is used for signaling the i2s_read_task to start recording
 */
bool mic_start_recording(mic_t* mic) {
    //Send an error if we're already recording
    if (mic->i2s_task_currently_recording) {
        ESP_LOGE(TAG, "Tried to start audio recording while another recording was still in process");
        return false;
    }
    //Reset the audio buf size/write prt
    for(uint8_t c = 0; c<M_NUMBER_OF_RECORDING_SEGMENTS; c++)
        mic->aud_buf_size[c] = 0;
    //Signal the i2s_read_task to start recording
    mic->i2s_task_currently_recording = true;
    return true;
}

/**
 * Stop recording and return a ptr to the audio buf
 * @param mic mic that was init and mic_start_recording has been called
 * @return aud_buf_info_t containing a ptr to the audio buf and its size,
 * SAME AUDIO BUF WILL BE OVERWRITTEN ON mic_start_recording
 */
aud_buf_info_t mic_stop_recording(mic_t* mic) {
    //Signal the i2s task to stop
    /*
    mic->i2s_task_currently_recording = false;
    //Wait for the i2s task to stop
    while (!mic->i2s_task_currently_resting)
        vTaskDelay(10);
    const aud_buf_info_t ret = {.aud_buf = mic->aud_buf, .aud_buf_size = mic->aud_buf_size};
    return ret;
    */
    const aud_buf_info_t ret = {.aud_buf = nullptr, 0};
    return ret;
}

/**
 * If mic->currently_recording records audio and writes it to mic_t.aud_buf
 * If false, this task will just wait
 * @param args mic_t ptr
 */
static void i2s_read_task(void *args) {
    mic_t* mic = args;
    printf("i2s_read_task started\n");

    //Enable i2s channel
    ESP_ERROR_CHECK(i2s_channel_enable(mic->chan));

    //First one sec of audio data gets read into this buffer, than it gets copied to the "real" mic_t.aud_buf audio buffers
    char* buf = malloc(M_TMP_BUF_SIZE);

    //We're recording in segments mic->aud_buf[aud_buf_segment_pos], M_TIME_SEC each segment, up to M_NUMBER_OF_RECORDING_SEGMENTS
    int aud_buf_segment_pos = 0;
    //We're later copying 2 of these segments in one of two audio callback bufs
    int callback_aud_buf_pos = 0;

    while (1) {

        //If we're currently not recording -> just sleep
        if (!mic->i2s_task_currently_recording) {
            mic->i2s_task_currently_resting = true;
            vTaskDelay(100 / portTICK_PERIOD_MS);
            continue;
        }

        //Signal that we're currently recording audio and aren't sleeping
        mic->i2s_task_currently_resting = false;

        //The size in bytes that got read from the i2s connection
        size_t n;
        //Read from the i2s chan into buf, 1s of audio gets read, so timeout is 1.2s
        if (i2s_channel_read(mic->chan, buf, M_TMP_BUF_SIZE, &n, 1200) == ESP_OK) {
            //We requested M_TMP_BUF_SIZE bytes, when a different amount got read this is an error
            if (n != M_TMP_BUF_SIZE)
                ESP_LOGI(TAG, "Error: read wrong num of bytes");
            else {

                //The currently selected audio segment to write
                uint8_t* current_audio_buf = mic->aud_buf[aud_buf_segment_pos];
                //The currently written size of this segment
                atomic_size_t* current_audio_buf_size = &mic->aud_buf_size[aud_buf_segment_pos];

                //The data we read is in two channel format, so alternating samples from the right and left channel
                //Meaning 3Bytes (24Bit sample size) are valid, the next 3Byte are from a non-existing channel (will be of 0 value)
                //and the next 3Bytes are valid again, and so on
                //Iterate over all read bytes
                for (size_t c = 0; c<n; c++) {

                    //We've one sample from the left and one from the right channel, so 6Bytes in total
                    //Index 0,1,2 are valid (first channel), 3,4,5 aren't (second, non-existing channel)
                    //So read only if index of mod 6 <= 2
                    if (c%6 <= 2 && *current_audio_buf_size < M_SINGLE_BUF_SIZE) {
                        //We're writing in the current audio buf
                        current_audio_buf[(*current_audio_buf_size)++] = buf[c];
                    } else if (*current_audio_buf_size >= M_SINGLE_BUF_SIZE) {
                        //If the current audio buf is full, we're recording the next segment
                        break;
                    } else if (buf[c] != 0) {
                        //If there is a byte that is != 0 in one of the bytes we're skipped because they belong to the non-existing channel
                        //we did something wrong and probably skipped the wrong bytes
                        ESP_LOGI(TAG, "Error: One of the skipped bytes from the other lr audio channel hods a value");
                        ESP_ERROR_CHECK(1);
                    }

                }

                //If there is a callback set to receive the recorded audio
                if(mic->segment_finished_callback) {
                    //Get the index of the audio buf/segment of the one before the current
                    const uint8_t first_aud_buf = !aud_buf_segment_pos ? M_NUMBER_OF_RECORDING_SEGMENTS - 1 : aud_buf_segment_pos - 1;
                    //Copy the first audio buf to the first part of or selected callback buf
                    memcpy(
                        mic->callback_aud_buf[callback_aud_buf_pos],
                        mic->aud_buf[first_aud_buf],
                        M_SINGLE_BUF_SIZE
                    );
                    //Copy the current audio buf/segment to the second half of or callback buf
                    memcpy(
                        mic->callback_aud_buf[callback_aud_buf_pos] + M_SINGLE_BUF_SIZE,
                        current_audio_buf,
                        M_SINGLE_BUF_SIZE
                    );

                    //Run the callback
                    mic->segment_finished_callback(mic->callback_aud_buf[callback_aud_buf_pos]);
                    //Switch the callback buf we're writing to
                    callback_aud_buf_pos = callback_aud_buf_pos ? 0 : 1;
                }
                //Next recording will be to the next audio segment
                (*current_audio_buf_size) = 0;
                aud_buf_segment_pos = (aud_buf_segment_pos + 1) % M_NUMBER_OF_RECORDING_SEGMENTS;

            }
        } else
            ESP_LOGE(TAG, "Read Task: i2s read failed\n");
        //We've to have a small wait (10 ticks) in this case, to give the rtos an option to schedule
        vTaskDelay(10);
    }
}
