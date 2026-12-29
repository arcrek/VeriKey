# VeriKey Unified ESP32-S3 Firmware Component
#
# Combines SDK-agnostic firmware/core/, hybrid firmware/modules/, shared
# canokey_codegen.cmake, external/canokey-core/canokey-crypto, and the
# ESP32-S3 HAL + TinyUSB adapters into a single ESP-IDF component consumable
# by both firmware/ports/esp32s3/main and test_app/.

get_filename_component(VK_REPO_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../../../.." ABSOLUTE)
set(VK_ESP32S3_PORT_DIR "${VK_REPO_ROOT}/firmware/ports/esp32s3")
set(VK_CANOKEY_CRYPTO_DIR "${VK_REPO_ROOT}/external/canokey-core/canokey-crypto")

include("${VK_REPO_ROOT}/firmware/core/CMakeLists.txt")
include("${VK_REPO_ROOT}/firmware/core/cmake/canokey_codegen.cmake")

set(VK_MODULES_SRCS
    "${VK_REPO_ROOT}/firmware/modules/oled_ssd1306/oled_ssd1306.c"
    "${VK_REPO_ROOT}/firmware/modules/input_buttons/input_buttons.c"
)

set(VK_ESP32S3_HAL_SRCS
    "${VK_ESP32S3_PORT_DIR}/hal/esp_hw_cfg.c"
    "${VK_ESP32S3_PORT_DIR}/hal/esp_platform.c"
    "${VK_ESP32S3_PORT_DIR}/hal/esp_storage.c"
    "${VK_ESP32S3_PORT_DIR}/hal/esp_crypto_psa.c"
    "${VK_ESP32S3_PORT_DIR}/hal/esp_ota.c"
    "${VK_ESP32S3_PORT_DIR}/hal/esp_bus.c"
    "${VK_ESP32S3_PORT_DIR}/usb/tusb_adapter.c"
)

set(VK_CANOKEY_CRYPTO_SRCS
    "${VK_CANOKEY_CRYPTO_DIR}/src/aes.c"
    "${VK_CANOKEY_CRYPTO_DIR}/src/algo.c"
    "${VK_CANOKEY_CRYPTO_DIR}/src/block-cipher.c"
    "${VK_CANOKEY_CRYPTO_DIR}/src/crc.c"
    "${VK_CANOKEY_CRYPTO_DIR}/src/crypto-util.c"
    "${VK_CANOKEY_CRYPTO_DIR}/src/des.c"
    "${VK_CANOKEY_CRYPTO_DIR}/src/ecc.c"
    "${VK_CANOKEY_CRYPTO_DIR}/src/hmac.c"
    "${VK_CANOKEY_CRYPTO_DIR}/src/keccak_p1600.c"
    "${VK_CANOKEY_CRYPTO_DIR}/src/memzero.c"
    "${VK_CANOKEY_CRYPTO_DIR}/src/ml-dsa-65.c"
    "${VK_CANOKEY_CRYPTO_DIR}/src/ml-kem-768.c"
    "${VK_CANOKEY_CRYPTO_DIR}/src/rand.c"
    "${VK_CANOKEY_CRYPTO_DIR}/src/rsa.c"
    "${VK_CANOKEY_CRYPTO_DIR}/src/sha.c"
    "${VK_CANOKEY_CRYPTO_DIR}/src/sha3.c"
    "${VK_CANOKEY_CRYPTO_DIR}/src/sm2_ke.c"
    "${VK_CANOKEY_CRYPTO_DIR}/src/sm3.c"
)

idf_component_register(
    SRCS
        ${VK_CORE_ALL_SRCS}
        ${VK_MODULES_SRCS}
        ${VK_ESP32S3_HAL_SRCS}
        ${VK_CANOKEY_CORE_SRCS}
        ${VK_CANOKEY_CRYPTO_SRCS}
    INCLUDE_DIRS
        "${VK_REPO_ROOT}/firmware/core/include"
        "${VK_REPO_ROOT}/firmware/core/usb"
        "${VK_REPO_ROOT}/firmware/modules/oled_ssd1306/include"
        "${VK_REPO_ROOT}/firmware/modules/input_buttons/include"
        "${VK_ESP32S3_PORT_DIR}/main"
        "${VK_ESP32S3_PORT_DIR}/hal"
        "${VK_ESP32S3_PORT_DIR}/usb"
        "${VK_CANOKEY_CRYPTO_DIR}/include"
    REQUIRES
        esp_system
        esp_hw_support
        esp_timer
        esp_partition
        esp_driver_gpio
        esp_driver_i2c
        esp_adc
        app_update
        nvs_flash
        mbedtls
        bootloader_support
        espressif__esp_tinyusb
)

vk_canokey_configure_target(${COMPONENT_LIB} ENABLE_NFC 0)

# Bridge ESP-IDF sdkconfig.h -> pure-C VK_CFG_* macros for all consumers
target_compile_options(${COMPONENT_LIB} PUBLIC
    "-include" "${VK_ESP32S3_PORT_DIR}/hal/esp_vk_config_bridge.h"
)

# Enable PSA Crypto (TF-PSA-Crypto / mbedTLS 4.1.1) in canokey-crypto
target_compile_definitions(${COMPONENT_LIB} PUBLIC USE_MBEDCRYPTO)

# Relax upstream canokey-crypto warnings while keeping VeriKey code strict
set_source_files_properties(${VK_CANOKEY_CRYPTO_SRCS} PROPERTIES
    COMPILE_OPTIONS "-Wno-error;-Wno-implicit-fallthrough;-Wno-unused-function;-Wno-unused-variable"
)
set_source_files_properties("${VK_CANOKEY_CRYPTO_DIR}/src/ecc.c" PROPERTIES
    COMPILE_DEFINITIONS "MBEDTLS_ECP_DP_ED25519=MBEDTLS_ECP_DP_NONE"
)
set_source_files_properties(
    "${VK_CANOKEY_CRYPTO_DIR}/src/ml-dsa-65.c"
    "${VK_CANOKEY_CRYPTO_DIR}/src/ml-kem-768.c"
    PROPERTIES COMPILE_OPTIONS "-UUSE_MBEDCRYPTO;-Wno-error"
)
