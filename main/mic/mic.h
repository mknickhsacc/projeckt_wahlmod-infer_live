//
// Created by as on 2026-06-16.
//

#ifndef BLINK_MIC_H
#define BLINK_MIC_H

#include <stdatomic.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <stdint.h>
#include <driver/i2s_types.h>

#include <hal/i2s_types.h>

//Audio sample rate for recording, should be a normal sample rate 8k, 16k, 22.05k, 48k
#define M_SAMPLE_RATE 22050u
//Size of one audio sample in bytes
#define M_SAMPLE_SIZE (I2S_DATA_BIT_WIDTH_24BIT / 8)
//Number of main audio bufs of size M_SINGLE_BUF_SIZE and time M_TIME_SEC
#define M_NUMBER_OF_RECORDING_SEGMENTS 4
//One callback buffer will hold multiple segments
#define M_NUMBER_OF_SEGMENTS_IN_CALLBACK 2
//The size of one audio buffer in seconds
#define M_TIME_SEC 1
//The size of one audio buffer
#define M_SINGLE_BUF_SIZE (M_SAMPLE_RATE * M_SAMPLE_SIZE * M_TIME_SEC)
//This is the size of the temp audio buf, this buf is used to receive data from i2s and then write it to the "real" buf
//This is needed because the i2s channel sends data for two channels (left and reight) and only one of the is valid
//Meaning we've to copy 3Bytes/1Sample (when 24Bit sample size) and that skip the next 3Bytes/1Sample
//So sample rate * sample size * 2 channel = 1s of audio
#define M_TMP_BUF_SIZE (M_SAMPLE_RATE * M_SAMPLE_SIZE * 2 /*Channels*/ * M_TIME_SEC /*Seconds*/)

typedef struct {
    uint8_t* aud_buf[M_NUMBER_OF_RECORDING_SEGMENTS];
    atomic_size_t aud_buf_size[M_NUMBER_OF_RECORDING_SEGMENTS];
    //I2S connection to the mic
    i2s_chan_handle_t chan;
    TaskHandle_t i2s_task;
    //i2s_read_task signals that it has stopped recording and is currently sleeping
    atomic_bool i2s_task_currently_resting;
    //i2s_read_task is currently recording audio
    atomic_bool i2s_task_currently_recording;
    void (*segment_finished_callback)(uint8_t* buf);
    uint8_t* callback_aud_buf[2];
} mic_t;

/**
 * When mic_stop_recording is called this returns the recorded audio buf + its size
 */
typedef struct {
    ///is allways a ptr to mic_t.aud_buf
    uint8_t* aud_buf;
    size_t aud_buf_size;
} aud_buf_info_t;

#ifdef __cplusplus
extern "C" {
#endif

mic_t* mic_init();

bool mic_start_recording(mic_t*);

aud_buf_info_t mic_stop_recording(mic_t*);

#ifdef __cplusplus
}
#endif
#endif //BLINK_MIC_H