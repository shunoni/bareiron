idf_component_register(
  SRC_DIRS "../../src"
  INCLUDE_DIRS "../../include"
  REQUIRES nvs_flash esp_wifi esp_netif esp_event esp_timer lwip fatfs sdmmc esp_driver_sdspi esp_driver_spi esp_driver_gpio esp_driver_ledc esp_driver_uart
)
