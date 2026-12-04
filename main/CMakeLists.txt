idf_component_register(SRCS "infer.cpp" nvs/nvs.c wifi/wifi.c mel_freq_spec/mel_spectrogram.c mic/mic.c http/http.c
                    INCLUDE_DIRS ".")

fatfs_create_rawflash_image(storage ../fatfs FLASH_IN_PROJECT PRESERVE_TIME)
