idf_component_register(
    SRCS "main.c"
    INCLUDE_DIRS "."
    REQUIRES
        esp_system
        esp_hw_support
        esp_driver_gpio
        spi_flash
        nvs_flash
        app_update
        verikey_crypto
        verikey_ui
        canokey_port
        verikey_usb
)
