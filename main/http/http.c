//
// Created by as on 2026-08-11.
//

#include "http.h"

#include <esp_log.h>
#include <mic/mic.h>
#include <sys/stat.h>
#include <nvs/nvs.h>

#include "freertos/task.h"


/*
 * Provides endpoints to
 * - start/stop a recording
 * - get information about the recording and the following processing of the recorded data
 * - download the audio data and the processed mel spectrum
 * - a web page for recording/downloading in a browser
 */

static const char *TAG = "http";

_Atomic(uint8_t*) current_aud_buf = nullptr;

void set_aud_buf(const mic_t* mic, const uint8_t buf_num) {
    static auto first_run = true;
    if(first_run) {
        first_run = false;
        return;
    }

    if(!current_aud_buf)
        current_aud_buf = malloc(M_SINGLE_BUF_SIZE * 2);
    if(!current_aud_buf) {
        ESP_LOGE(TAG, "Can't alloc current_aud_buf");
        return;
    }

    const uint8_t first_buf_num = buf_num ? buf_num -1 : M_NUMBER_OF_RECORDING_SEGMENTS-1;

    memcpy(
        current_aud_buf,
        mic->aud_buf[first_buf_num],
        M_SINGLE_BUF_SIZE
    );
    memcpy(
        current_aud_buf + M_SINGLE_BUF_SIZE,
        mic->aud_buf[buf_num],
        M_SINGLE_BUF_SIZE
    );
}

///File holding the html document served on /
char* root_file = nullptr;

///This handler downloads the last recorded audio buffer
static esp_err_t get_aud_buf_handler(httpd_req_t *req) {
    httpd_resp_set_type(req, "text/plain");

    if(!current_aud_buf) {
        ESP_LOGE(TAG, "Called get_aud_buf_handler while current_aud_buf is NULL");
        return ESP_OK;
    }

    char* my_buf = (char*) current_aud_buf;

    //The audio buf is downloaded in parts, 1s each
    size_t remaining_size = M_SINGLE_BUF_SIZE * 2;
    //Iterate as long as there is some remaining size to download
    for (uint16_t c = 0; remaining_size>0; c++) {
        //On each iteration the user downloads one chunk (sample rate * sample size = 1s of audio data)
        constexpr uint32_t chunk = M_SAMPLE_RATE*M_SAMPLE_SIZE;
        //If the remaining size is smaller than one chunk, we're only downloading the remaining size
        const size_t size_to_send = (remaining_size < chunk) ? remaining_size : chunk;
        //Send one chunk of audio data to the user
        ESP_ERROR_CHECK(httpd_resp_send_chunk(req, &my_buf[c*chunk], size_to_send));
        //Subtract the send data from the remaining data
        remaining_size -= size_to_send;
    }

    //Close the http connection
    ESP_ERROR_CHECK(httpd_resp_set_hdr(req, "Connection", "close"));
    ESP_ERROR_CHECK(httpd_resp_send_chunk(req, NULL, 0));

    return ESP_OK;
}





///Serve a html/js page that allows to use the other endpoints in a browser
static esp_err_t get_root_handler(httpd_req_t *req) {
    ESP_ERROR_CHECK(httpd_resp_set_hdr(req, "Connection", "close"));
    ESP_ERROR_CHECK(httpd_resp_send(req, root_file, strlen(root_file) +1));
    return ESP_OK;
}


static const httpd_uri_t aud_buf_handler = {
    .uri       = "/aud_buf",
    .method    = HTTP_GET,
    .handler   = get_aud_buf_handler,
    .user_ctx  = NULL
};


static const httpd_uri_t root_handler = {
    .uri       = "/",
    .method    = HTTP_GET,
    .handler   = get_root_handler,
    .user_ctx  = NULL
};

///Starts the web server and register the urls to their handlers
httpd_handle_t start_webserver(){
    ///Load the html file for /
    mount();
    root_file = get_file("/mnt/index.html", NULL, 0);
    umount();

    //Create the http server
    httpd_handle_t server = NULL;
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    //Remove open sockets if we hit the limit
    config.lru_purge_enable = true;
    config.max_open_sockets = 7;

    //Start the server end register all handlers
    if (httpd_start(&server, &config) == ESP_OK) {
        ESP_LOGI(TAG, "Server ok, registering the URI handlers...");
        httpd_register_uri_handler(server, &root_handler);
        httpd_register_uri_handler(server, &aud_buf_handler);
        return server;
    }
    ESP_LOGI(TAG, "Error starting server");
    return NULL;
}