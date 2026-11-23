idf_component_register(
    SRCS "test_verikey_phase1.c"
    INCLUDE_DIRS "." "${CMAKE_CURRENT_LIST_DIR}/../../main"
    REQUIRES
        unity
        nvs_flash
        verikey_crypto
        verikey_ui
        canokey_port
        verikey_usb
)
