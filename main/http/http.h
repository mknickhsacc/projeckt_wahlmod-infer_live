//
// Created by as on 2026-08-11.
//

#ifndef BLINK_HTTP_H
#define BLINK_HTTP_H

#include <esp_http_server.h>
#include "../mic/mic.h"

httpd_handle_t start_webserver();

void set_aud_buf(uint8_t* buf);

#endif //BLINK_HTTP_H