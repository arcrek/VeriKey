set(CANOKEY_DIR "${CMAKE_CURRENT_LIST_DIR}/../../external/canokey-core")

if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    # Release version fields for VeriKey Phase 1
    set(CANOKEY_FIDO_FIRMWARE_VERSION 1)
    set(CANOKEY_CTAPHID_DEVICE_VERSION "1.0.0")
    set(CANOKEY_USB_BCD_DEVICE 0x0100)
    set(CANOKEY_PIV_VERSION "5.4.3")
    set(CANOKEY_OATH_VERSION "5.4.3")
    include("${CANOKEY_DIR}/cmake/ReleaseVersions.cmake")

    # Generate tinycbor 7.0 shim headers
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/tinycbor")
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/tinycbor/tinycbor-export.h"
        "#ifndef CBOR_API\n#define CBOR_API\n#endif\n")
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/tinycbor/tinycbor-version.h"
        "#define TINYCBOR_VERSION_MAJOR 7\n#define TINYCBOR_VERSION_MINOR 0\n#define TINYCBOR_VERSION_PATCH 0\n")

    # Generate pre-encoded CBOR segments for ctap_get_info
    set(CTAP_GET_INFO_INC "${CMAKE_CURRENT_BINARY_DIR}/ctap_get_info_cbor.inc")
    find_program(PYTHON_EXE NAMES python3 python REQUIRED)
    execute_process(
        COMMAND ${PYTHON_EXE}
            "${CANOKEY_DIR}/scripts/gen_ctap_get_info.py"
            --headers
                "${CANOKEY_DIR}/applets/ctap/ctap-internal.h"
                "${CANOKEY_DIR}/applets/ctap/cose-key.h"
                "${CANOKEY_RELEASE_VERSION_HEADER}"
            --restrict-algorithms 0
            --credential-id-size 70
            --output "${CTAP_GET_INFO_INC}"
        RESULT_VARIABLE GEN_CTAP_RES
    )
    if(NOT GEN_CTAP_RES EQUAL 0)
        message(FATAL_ERROR "Failed to generate ctap_get_info_cbor.inc")
    endif()

    # Generate canokey-core-git-rev.h
    set(GIT_REV_H "${CMAKE_CURRENT_BINARY_DIR}/canokey-core-git-rev.h")
    execute_process(
        COMMAND ${CMAKE_COMMAND}
            -DSOURCE_DIR=${CANOKEY_DIR}
            -DOUTPUT_FILE=${GIT_REV_H}
            -P "${CANOKEY_DIR}/scripts/gen_git_rev_header.cmake"
        RESULT_VARIABLE GEN_REV_RES
    )
    if(NOT GEN_REV_RES EQUAL 0)
        file(WRITE "${GIT_REV_H}" "#pragma once\n#define CANOKEY_CORE_GIT_REV \"verikey\"\n")
    endif()
endif()

# Core sources (NOTE: applets/admin is intentionally EXCLUDED per security policy)
set(CANOKEY_CORE_SRCS
    "${CANOKEY_DIR}/src/apdu.c"
    "${CANOKEY_DIR}/src/applets.c"
    "${CANOKEY_DIR}/src/common.c"
    "${CANOKEY_DIR}/src/device.c"
    "${CANOKEY_DIR}/src/fs.c"
    "${CANOKEY_DIR}/src/key.c"
    "${CANOKEY_DIR}/src/pin.c"
    "${CANOKEY_DIR}/src/pke.c"
    "${CANOKEY_DIR}/src/platform-config.c"
    "${CANOKEY_DIR}/applets/ctap/ctap-parser.c"
    "${CANOKEY_DIR}/applets/ctap/ctap.c"
    "${CANOKEY_DIR}/applets/ctap/secret.c"
    "${CANOKEY_DIR}/applets/ctap/u2f.c"
    "${CANOKEY_DIR}/applets/oath/oath.c"
    "${CANOKEY_DIR}/applets/openpgp/key.c"
    "${CANOKEY_DIR}/applets/openpgp/openpgp.c"
    "${CANOKEY_DIR}/applets/pass/pass.c"
    "${CANOKEY_DIR}/applets/piv/piv-attestation.c"
    "${CANOKEY_DIR}/applets/piv/piv.c"
    "${CANOKEY_DIR}/interfaces/USB/class/ccid/ccid.c"
    "${CANOKEY_DIR}/interfaces/USB/class/ctaphid/ctaphid.c"
    "${CANOKEY_DIR}/littlefs/lfs.c"
    "${CANOKEY_DIR}/littlefs/lfs_util.c"
    "${CANOKEY_DIR}/tinycbor/src/cborencoder.c"
    "${CANOKEY_DIR}/tinycbor/src/cborparser.c"
)

idf_component_register(
    SRCS
        "lfs_port.c"
        "device_port.c"
        "applet_hooks.c"
        ${CANOKEY_CORE_SRCS}
    INCLUDE_DIRS
        "include"
    REQUIRES
        esp_partition
        esp_timer
        esp_hw_support
        nvs_flash
        mbedtls
        verikey_crypto
        verikey_ui
)

target_include_directories(${COMPONENT_LIB}
    SYSTEM PUBLIC
        "${CANOKEY_DIR}/include"
        "${CANOKEY_DIR}/littlefs"
        "${CANOKEY_DIR}/tinycbor/src"
        "${CMAKE_CURRENT_BINARY_DIR}/tinycbor"
        "${CMAKE_CURRENT_BINARY_DIR}"
        "${CANOKEY_DIR}/interfaces/USB/device"
        "${CANOKEY_DIR}/interfaces/USB/core/inc"
        "${CANOKEY_DIR}/interfaces/USB/class/ccid"
        "${CANOKEY_DIR}/interfaces/USB/class/ctaphid"
        "${CANOKEY_DIR}/interfaces/USB/class/kbdhid"
        "${CANOKEY_DIR}/interfaces/USB/class/webusb"
)

target_compile_definitions(${COMPONENT_LIB}
    PUBLIC
        CTAP_RESTRICT_ALGORITHMS=0
        ENABLE_NFC=0
        ENABLE_APPLET_NDEF=0
        ENABLE_PASS=0
        ENABLE_IFACE_CTAPHID=1
        ENABLE_IFACE_WEBUSB=0
        ENABLE_IFACE_CCID=1
        ENABLE_IFACE_KBDHID=0
    PRIVATE
        CBOR_NO_FLOATING_POINT
        CBOR_STATIC_DEFINE
        CBOR_PARSER_MAX_RECURSIONS=4
        USBD_PRODUCT_STRING="VeriKey"
)

# Keep strict warnings on VeriKey port code; relax upstream canokey-core / littlefs / tinycbor warnings under GCC 15
set_source_files_properties(${CANOKEY_CORE_SRCS} PROPERTIES
    COMPILE_OPTIONS "-Wno-error;-Wno-unused-function;-Wno-unused-variable;-Wno-format;-Wno-sign-compare;-Wno-maybe-uninitialized;-Wno-implicit-fallthrough"
)

# Wrap wait_for_user_presence so VeriKey's per-slot UV gate + edge-triggered
# BTN_OK / GPIO0 BOOT prompt runs without modifying external/canokey-core.
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=wait_for_user_presence")
