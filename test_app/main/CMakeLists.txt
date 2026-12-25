idf_component_register(
    SRCS "test_verikey_phase1.c"
    INCLUDE_DIRS "." "${CMAKE_CURRENT_LIST_DIR}/../../firmware/ports/esp32s3/main"
    REQUIRES
        unity
        nvs_flash
        verikey_fw
)
