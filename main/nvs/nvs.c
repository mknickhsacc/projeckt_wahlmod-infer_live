//
// Created by as on 2026-10-31.
//

#include "nvs.h"

#include "esp_vfs_fat.h"
#include <sys/stat.h>

static const char* TAG = "nvs";

bool is_mounted = false;

///Mount the storage nor flash partition to /mnt
void mount() {
    if(is_mounted)
        ESP_LOGE(TAG, "FS already mounted, can't mount again");
    const esp_vfs_fat_mount_config_t mount_config = {
        .max_files = 4,
        .format_if_mount_failed = false,
        .allocation_unit_size = CONFIG_WL_SECTOR_SIZE,
        .use_one_fat = false,
    };
    ESP_ERROR_CHECK(esp_vfs_fat_spiflash_mount_ro("/mnt", "storage", &mount_config));
    is_mounted = true;
}

///Unmount the nor flash partition from /mnt
void umount() {
    if(!is_mounted)
        ESP_LOGE(TAG, "FS already unmounted, can't unmount again");
    ESP_ERROR_CHECK(esp_vfs_fat_spiflash_unmount_ro("/mnt", "storage"));
    is_mounted = false;
}

char* get_file(const char* path, void* buf, size_t size) {
    if(!is_mounted) {
        ESP_LOGE(TAG, "Can't get_file when fs isn't mounted");
        return NULL;
    }

    struct stat file_stat;
    if(stat(path, &file_stat)) {
        ESP_LOGE(TAG, "Can't get file size for %s", path);
        return NULL;
    }

    if(buf == NULL && size != 0) {
        ESP_LOGE(TAG, "Giving buf = NULL and size != 0 to get_file makes no sense");
        return NULL;
    }

    if(!buf) {
        buf = malloc(file_stat.st_size);
        size = file_stat.st_size;
    }

    if(!buf) {
        ESP_LOGE(TAG, "buf shouldn't be NULL at this point");
        return NULL;
    }

    if(file_stat.st_size > size) {
        ESP_LOGE(TAG, "Can't put file %s of size %ld in to buffer of size %ld", path, file_stat.st_size, size);
        return NULL;
    }

    FILE* f = fopen(path, "r");
    if(!f) {
        ESP_LOGE(TAG, "Can't open file %s", path);
        return NULL;
    }

    if(fread(buf, 1, file_stat.st_size, f) != file_stat.st_size)
        ESP_LOGE(TAG, "Can't read file %s", path);
    fclose(f);

    return buf;
}

