idf_component_register(SRCS "obd2.c"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_driver_twai
                       PRIV_REQUIRES esp_timer)
