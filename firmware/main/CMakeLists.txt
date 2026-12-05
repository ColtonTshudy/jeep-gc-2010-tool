idf_component_register(SRCS "main.c" "fuel.c" "obd_all.c" "web.c"
                       INCLUDE_DIRS "."
                       EMBED_FILES "index.html" "manifest.webmanifest" "sw.js"
                                   "icon-192.png" "icon-512.png"
                       # MINIMAL_BUILD only builds what is listed here, so the
                       # board's hardware must be pulled in explicitly:
                       #   esp_psram        - octal PSRAM init (CONFIG_SPIRAM)
                       #   esp_driver_gpio  - IO1/IO2 header and other GPIO
                       #   obd2             - OBD-II over CAN (components/obd2)
                       #   esp_wifi ... esp_http_server - phone display
                       PRIV_REQUIRES esp_psram esp_driver_gpio esp_timer obd2
                                     esp_wifi esp_netif esp_event nvs_flash esp_http_server)
