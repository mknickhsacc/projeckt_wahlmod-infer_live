//
// Created by as on 2026-10-31.
//

#ifndef INFER_NVS_H
#define INFER_NVS_H
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

    void mount();
    void umount();
    char* get_file(const char* path, void* buf, size_t size);

#ifdef __cplusplus
}
#endif

#endif //INFER_NVS_H