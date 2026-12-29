cmake_minimum_required(VERSION 3.16)
project(verikey_host_sim C)

enable_testing()

get_filename_component(VK_REPO_ROOT "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(VK_CANOKEY_CRYPTO_DIR "${VK_REPO_ROOT}/external/canokey-core/canokey-crypto")

include("${VK_REPO_ROOT}/firmware/core/CMakeLists.txt")
include("${VK_REPO_ROOT}/firmware/core/cmake/canokey_codegen.cmake")

set(VK_HOST_SIM_SRCS
    "${CMAKE_CURRENT_LIST_DIR}/mock_hal.c"
    "${CMAKE_CURRENT_LIST_DIR}/test_core_and_modules.c"
    ${VK_CORE_ALL_SRCS}
    "${VK_REPO_ROOT}/firmware/modules/oled_ssd1306/oled_ssd1306.c"
    "${VK_REPO_ROOT}/firmware/modules/input_buttons/input_buttons.c"
    ${VK_CANOKEY_CORE_SRCS}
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
    "${VK_CANOKEY_CRYPTO_DIR}/src/aes.c"
)

add_executable(verikey_host_sim ${VK_HOST_SIM_SRCS})

target_include_directories(verikey_host_sim PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}"
    ${VK_CORE_INCLUDE_DIRS}
    "${VK_REPO_ROOT}/firmware/modules/oled_ssd1306/include"
    "${VK_REPO_ROOT}/firmware/modules/input_buttons/include"
    "${VK_CANOKEY_CRYPTO_DIR}/include"
)

vk_canokey_configure_target(verikey_host_sim ENABLE_NFC 0)

# Configure host-sim as ESP32-S3 full preset with RFC 8032 TV1 test public key
# and VK_CFG_ALLOW_UNSIGNED_OTA=0 (fail-closed production OTA security)
target_compile_definitions(verikey_host_sim PRIVATE
    VK_TARGET_MCU=VK_MCU_ESP32S3
    VK_CFG_OLED=1
    VK_CFG_NAV_BUTTONS=1
    VK_CFG_HAS_BATTERY_SENSE=0
    VK_CFG_ALLOW_UNSIGNED_OTA=0
    "VK_CFG_BOARD_PRESET=\"esp32s3-full\""
    "VK_OTA_RELEASE_PUBKEY_HEX=\"d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a\""
    SHA1_CTX_DIGEST_WORDS=8
    SHA256_CTX_DIGEST_WORDS=12
    SHA512_CTX_DIGEST_WORDS=20
)

set_target_properties(verikey_host_sim PROPERTIES
    C_STANDARD 11
    C_EXTENSIONS ON
)

target_compile_options(verikey_host_sim PRIVATE -Wall -Wextra)

set_source_files_properties(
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
    PROPERTIES COMPILE_OPTIONS "-Wno-error;-Wno-unused-function;-Wno-unused-variable;-Wno-implicit-fallthrough;-Wno-sign-compare"
)

add_test(NAME verikey_core_and_modules COMMAND verikey_host_sim)

# Second host-sim target validating 128x64 OLED layout & local USB-C breadboard config
add_executable(verikey_host_sim_oled64 ${VK_HOST_SIM_SRCS})

target_include_directories(verikey_host_sim_oled64 PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}"
    ${VK_CORE_INCLUDE_DIRS}
    "${VK_REPO_ROOT}/firmware/modules/oled_ssd1306/include"
    "${VK_REPO_ROOT}/firmware/modules/input_buttons/include"
    "${VK_CANOKEY_CRYPTO_DIR}/include"
)

vk_canokey_configure_target(verikey_host_sim_oled64 ENABLE_NFC 0)

target_compile_definitions(verikey_host_sim_oled64 PRIVATE
    VK_TARGET_MCU=VK_MCU_ESP32S3
    VK_CFG_OLED=1
    VK_CFG_OLED_HEIGHT=64
    VK_CFG_NAV_BUTTONS=1
    VK_CFG_HAS_BATTERY_SENSE=0
    VK_CFG_ALLOW_UNSIGNED_OTA=0
    "VK_CFG_BOARD_PRESET=\"esp32s3-full\""
    "VK_OTA_RELEASE_PUBKEY_HEX=\"d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a\""
    SHA1_CTX_DIGEST_WORDS=8
    SHA256_CTX_DIGEST_WORDS=12
    SHA512_CTX_DIGEST_WORDS=20
)

set_target_properties(verikey_host_sim_oled64 PROPERTIES
    C_STANDARD 11
    C_EXTENSIONS ON
)

target_compile_options(verikey_host_sim_oled64 PRIVATE -Wall -Wextra)

add_test(NAME verikey_core_and_modules_oled64 COMMAND verikey_host_sim_oled64)
