# VeriKey STM32U585 Zephyr RTOS Application (WeAct STM32U585CIU6)
#
# Links SDK-agnostic firmware/core/, hybrid firmware/modules/, shared
# canokey_codegen.cmake, external/canokey-core/canokey-crypto, and the
# STM32U585 HAL + Zephyr usbd composite adapter.

cmake_minimum_required(VERSION 3.20.0)

# Make out-of-tree board boards/weact/weact_stm32u585 discoverable automatically
list(APPEND BOARD_ROOT "${CMAKE_CURRENT_LIST_DIR}")

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(verikey_stm32u585 LANGUAGES C)

get_filename_component(VK_REPO_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
set(VK_STM32_PORT_DIR "${CMAKE_CURRENT_LIST_DIR}")
set(VK_CANOKEY_CRYPTO_DIR "${VK_REPO_ROOT}/external/canokey-core/canokey-crypto")

include("${VK_REPO_ROOT}/firmware/core/CMakeLists.txt")
include("${VK_REPO_ROOT}/firmware/core/cmake/canokey_codegen.cmake")

set(VK_MODULES_SRCS
    "${VK_REPO_ROOT}/firmware/modules/oled_ssd1306/oled_ssd1306.c"
    "${VK_REPO_ROOT}/firmware/modules/input_buttons/input_buttons.c"
)

set(VK_STM32_HAL_SRCS
    "${VK_STM32_PORT_DIR}/src/main.c"
    "${VK_STM32_PORT_DIR}/src/hal_platform.c"
    "${VK_STM32_PORT_DIR}/src/hal_bus.c"
    "${VK_STM32_PORT_DIR}/src/hal_storage.c"
    "${VK_STM32_PORT_DIR}/src/hal_crypto_nontfm.c"
    "${VK_STM32_PORT_DIR}/src/hal_ota_stub.c"
    "${VK_STM32_PORT_DIR}/usb/usbd_verikey.c"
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

target_sources(app PRIVATE
    ${VK_CORE_ALL_SRCS}
    ${VK_MODULES_SRCS}
    ${VK_STM32_HAL_SRCS}
    ${VK_CANOKEY_CORE_SRCS}
    ${VK_CANOKEY_CRYPTO_SRCS}
)

target_include_directories(app PRIVATE
    ${VK_CORE_INCLUDE_DIRS}
    "${VK_REPO_ROOT}/firmware/modules/oled_ssd1306/include"
    "${VK_REPO_ROOT}/firmware/modules/input_buttons/include"
    "${VK_STM32_PORT_DIR}/src"
    "${VK_STM32_PORT_DIR}/usb"
    "${VK_STM32_PORT_DIR}/include_shim"
    "${VK_CANOKEY_CRYPTO_DIR}/include"
)

if(CONFIG_VERIKEY_MOD_NFC_PN7160)
    set(_vk_enable_nfc 1)
else()
    set(_vk_enable_nfc 0)
endif()

vk_canokey_codegen(
    GEN_DIR "${CMAKE_CURRENT_BINARY_DIR}/canokey_gen"
    ENABLE_NFC ${_vk_enable_nfc}
)

target_include_directories(app SYSTEM PRIVATE ${VK_CANOKEY_INCLUDE_DIRS})
target_compile_definitions(app PRIVATE
    ${VK_CANOKEY_PUBLIC_DEFS}
    ${VK_CANOKEY_PRIVATE_DEFS}
    USE_MBEDCRYPTO
)

# Force-include Zephyr Kconfig -> pure-C VK_CFG_* bridge for app sources
target_compile_options(app PRIVATE
    "-include" "${VK_STM32_PORT_DIR}/src/stm32_vk_config_bridge.h"
)

# Apply linker wraps (-Wl,--wrap=wait_for_user_presence; + is_nfc when NFC enabled)
zephyr_ld_options(${VK_CANOKEY_LINK_WRAPS})

# Relax upstream third-party warnings while keeping VeriKey code strict
set_source_files_properties(${VK_CANOKEY_CORE_SRCS} PROPERTIES
    COMPILE_OPTIONS "${VK_CANOKEY_UPSTREAM_COMPILE_OPTIONS};-Wno-format-security"
)
set_source_files_properties(${VK_CANOKEY_CRYPTO_SRCS} PROPERTIES
    COMPILE_OPTIONS "-Wno-error;-Wno-implicit-fallthrough;-Wno-unused-function;-Wno-unused-variable;-Wno-sign-compare"
)
set_source_files_properties("${VK_CANOKEY_CRYPTO_DIR}/src/ecc.c" PROPERTIES
    COMPILE_DEFINITIONS "MBEDTLS_ECP_DP_ED25519=MBEDTLS_ECP_DP_NONE"
)
set_source_files_properties(
    "${VK_CANOKEY_CRYPTO_DIR}/src/ml-dsa-65.c"
    "${VK_CANOKEY_CRYPTO_DIR}/src/ml-kem-768.c"
    PROPERTIES COMPILE_OPTIONS "-UUSE_MBEDCRYPTO;-Wno-error"
)
