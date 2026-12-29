# VeriKey Shared canokey-core Codegen & Linker-Wrap Module
#
# Shared across ESP-IDF (firmware/ports/esp32s3), Zephyr (firmware/ports/stm32u585),
# and Linux host-sim (firmware/host_sim) so all targets generate identical:
#   - firmware-version.h (via ReleaseVersions.cmake)
#   - tinycbor/tinycbor-export.h & tinycbor/tinycbor-version.h (7.0 shims)
#   - ctap_get_info_cbor.inc (--restrict-algorithms 0 --credential-id-size 70)
#   - canokey-core-git-rev.h
#   - Linker wraps: -Wl,--wrap=wait_for_user_presence (always) and
#                   -Wl,--wrap=is_nfc (when ENABLE_NFC=1 / VK_CFG_NFC_PN7160=1)
#
# Security Policy:
#   external/canokey-core/applets/admin is intentionally EXCLUDED from
#   VK_CANOKEY_CORE_SRCS across all targets.

include_guard(GLOBAL)

# Resolve repository root relative to firmware/core/cmake/
get_filename_component(VK_REPO_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)

if(NOT DEFINED VK_CANOKEY_DIR)
    set(VK_CANOKEY_DIR "${VK_REPO_ROOT}/external/canokey-core")
endif()

# Core sources shared across all MCU ports (applets/admin intentionally EXCLUDED)
set(VK_CANOKEY_CORE_SRCS
    "${VK_CANOKEY_DIR}/src/apdu.c"
    "${VK_CANOKEY_DIR}/src/applets.c"
    "${VK_CANOKEY_DIR}/src/common.c"
    "${VK_CANOKEY_DIR}/src/device.c"
    "${VK_CANOKEY_DIR}/src/fs.c"
    "${VK_CANOKEY_DIR}/src/key.c"
    "${VK_CANOKEY_DIR}/src/pin.c"
    "${VK_CANOKEY_DIR}/src/pke.c"
    "${VK_CANOKEY_DIR}/src/platform-config.c"
    "${VK_CANOKEY_DIR}/applets/ctap/ctap-parser.c"
    "${VK_CANOKEY_DIR}/applets/ctap/ctap.c"
    "${VK_CANOKEY_DIR}/applets/ctap/secret.c"
    "${VK_CANOKEY_DIR}/applets/ctap/u2f.c"
    "${VK_CANOKEY_DIR}/applets/oath/oath.c"
    "${VK_CANOKEY_DIR}/applets/openpgp/key.c"
    "${VK_CANOKEY_DIR}/applets/openpgp/openpgp.c"
    "${VK_CANOKEY_DIR}/applets/pass/pass.c"
    "${VK_CANOKEY_DIR}/applets/piv/piv-attestation.c"
    "${VK_CANOKEY_DIR}/applets/piv/piv.c"
    "${VK_CANOKEY_DIR}/interfaces/USB/class/ccid/ccid.c"
    "${VK_CANOKEY_DIR}/interfaces/USB/class/ctaphid/ctaphid.c"
    "${VK_CANOKEY_DIR}/littlefs/lfs.c"
    "${VK_CANOKEY_DIR}/littlefs/lfs_util.c"
    "${VK_CANOKEY_DIR}/tinycbor/src/cborencoder.c"
    "${VK_CANOKEY_DIR}/tinycbor/src/cborparser.c"
)

# Relax upstream third-party warnings while keeping VeriKey code strict
set(VK_CANOKEY_UPSTREAM_COMPILE_OPTIONS
    "-Wno-error"
    "-Wno-unused-function"
    "-Wno-unused-variable"
    "-Wno-format"
    "-Wno-sign-compare"
    "-Wno-maybe-uninitialized"
    "-Wno-implicit-fallthrough"
)

# Generate canokey-core build-time headers into GEN_DIR.
#
# Usage:
#   vk_canokey_codegen(
#       [GEN_DIR <dir>]            # Defaults to ${CMAKE_CURRENT_BINARY_DIR}
#       [CANOKEY_DIR <dir>]        # Defaults to ${VK_CANOKEY_DIR}
#       [ENABLE_NFC <0|1|ON|OFF>]  # Defaults to 0
#   )
#
# Outputs in caller scope:
#   VK_CANOKEY_GEN_DIR
#   VK_CANOKEY_INCLUDE_DIRS
#   VK_CANOKEY_PUBLIC_DEFS
#   VK_CANOKEY_PRIVATE_DEFS
#   VK_CANOKEY_LINK_WRAPS
function(vk_canokey_codegen)
    cmake_parse_arguments(ARG "" "GEN_DIR;CANOKEY_DIR;ENABLE_NFC" "" ${ARGN})

    if(NOT ARG_CANOKEY_DIR)
        set(ARG_CANOKEY_DIR "${VK_CANOKEY_DIR}")
    endif()
    if(NOT ARG_GEN_DIR)
        set(ARG_GEN_DIR "${CMAKE_CURRENT_BINARY_DIR}")
    endif()

    if(ARG_ENABLE_NFC)
        set(_vk_enable_nfc 1)
    else()
        set(_vk_enable_nfc 0)
    endif()

    if(NOT CMAKE_BUILD_EARLY_EXPANSION)
        file(MAKE_DIRECTORY "${ARG_GEN_DIR}")
        file(MAKE_DIRECTORY "${ARG_GEN_DIR}/tinycbor")

        # Supply VeriKey release version fields via CANOKEY_VERSIONS_FILE so
        # upstream ReleaseVersions.cmake preserves them instead of zeroing.
        set(_vk_versions_cmake "${ARG_GEN_DIR}/verikey-canokey-versions.cmake")
        set(_vk_versions_content
            "set(CANOKEY_FIDO_FIRMWARE_VERSION 1)\n"
            "set(CANOKEY_CTAPHID_DEVICE_VERSION \"1.0.1\")\n"
            "set(CANOKEY_USB_BCD_DEVICE 0x0101)\n"
            "set(CANOKEY_PIV_VERSION \"5.4.3\")\n"
            "set(CANOKEY_OATH_VERSION \"5.4.3\")\n"
        )
        string(CONCAT _vk_versions_str ${_vk_versions_content})
        if(EXISTS "${_vk_versions_cmake}")
            file(READ "${_vk_versions_cmake}" _vk_versions_existing)
        else()
            set(_vk_versions_existing "")
        endif()
        if(NOT _vk_versions_existing STREQUAL _vk_versions_str)
            file(WRITE "${_vk_versions_cmake}" "${_vk_versions_str}")
        endif()

        set(CANOKEY_VERSIONS_FILE "${_vk_versions_cmake}")
        include("${ARG_CANOKEY_DIR}/cmake/ReleaseVersions.cmake")
        if(NOT "${ARG_GEN_DIR}" STREQUAL "${CMAKE_CURRENT_BINARY_DIR}")
            configure_file("${CANOKEY_RELEASE_VERSION_HEADER}"
                           "${ARG_GEN_DIR}/firmware-version.h" COPYONLY)
            set(CANOKEY_RELEASE_VERSION_HEADER "${ARG_GEN_DIR}/firmware-version.h")
        endif()

        # Generate TinyCBOR 7.0 shim headers (write only on change to preserve build cache)
        set(_tinycbor_export "${ARG_GEN_DIR}/tinycbor/tinycbor-export.h")
        if(NOT EXISTS "${_tinycbor_export}")
            file(WRITE "${_tinycbor_export}"
                "#ifndef CBOR_API\n#define CBOR_API\n#endif\n")
        endif()

        set(_tinycbor_version "${ARG_GEN_DIR}/tinycbor/tinycbor-version.h")
        if(NOT EXISTS "${_tinycbor_version}")
            file(WRITE "${_tinycbor_version}"
                "#define TINYCBOR_VERSION_MAJOR 7\n#define TINYCBOR_VERSION_MINOR 0\n#define TINYCBOR_VERSION_PATCH 0\n")
        endif()

        # Generate pre-encoded CBOR segments for ctap_get_info
        set(_ctap_get_info_inc "${ARG_GEN_DIR}/ctap_get_info_cbor.inc")
        find_program(_vk_python_exe NAMES python3 python REQUIRED)
        execute_process(
            COMMAND "${_vk_python_exe}"
                "${ARG_CANOKEY_DIR}/scripts/gen_ctap_get_info.py"
                --headers
                    "${ARG_CANOKEY_DIR}/applets/ctap/ctap-internal.h"
                    "${ARG_CANOKEY_DIR}/applets/ctap/cose-key.h"
                    "${CANOKEY_RELEASE_VERSION_HEADER}"
                --restrict-algorithms 0
                --credential-id-size 70
                --output "${_ctap_get_info_inc}"
            RESULT_VARIABLE _gen_ctap_res
        )
        if(NOT _gen_ctap_res EQUAL 0)
            message(FATAL_ERROR "Failed to generate ${_ctap_get_info_inc} (exit ${_gen_ctap_res})")
        endif()

        # Generate canokey-core-git-rev.h with deterministic fallback
        set(_git_rev_h "${ARG_GEN_DIR}/canokey-core-git-rev.h")
        execute_process(
            COMMAND "${CMAKE_COMMAND}"
                "-DSOURCE_DIR=${ARG_CANOKEY_DIR}"
                "-DOUTPUT_FILE=${_git_rev_h}"
                -P "${ARG_CANOKEY_DIR}/scripts/gen_git_rev_header.cmake"
            RESULT_VARIABLE _gen_rev_res
        )
        if(NOT _gen_rev_res EQUAL 0)
            file(WRITE "${_git_rev_h}" "#pragma once\n#define CANOKEY_CORE_GIT_REV \"verikey\"\n")
        endif()
    endif()

    set(_include_dirs
        "${ARG_CANOKEY_DIR}/include"
        "${ARG_CANOKEY_DIR}/applets/ctap"
        "${ARG_CANOKEY_DIR}/littlefs"
        "${ARG_CANOKEY_DIR}/tinycbor/src"
        "${ARG_GEN_DIR}/tinycbor"
        "${ARG_GEN_DIR}"
        "${ARG_CANOKEY_DIR}/interfaces/USB/device"
        "${ARG_CANOKEY_DIR}/interfaces/USB/core/inc"
        "${ARG_CANOKEY_DIR}/interfaces/USB/class/ccid"
        "${ARG_CANOKEY_DIR}/interfaces/USB/class/ctaphid"
        "${ARG_CANOKEY_DIR}/interfaces/USB/class/kbdhid"
        "${ARG_CANOKEY_DIR}/interfaces/USB/class/webusb"
    )

    set(_public_defs
        "CTAP_RESTRICT_ALGORITHMS=0"
        "ENABLE_NFC=${_vk_enable_nfc}"
        "ENABLE_APPLET_NDEF=0"
        "ENABLE_PASS=0"
        "ENABLE_IFACE_CTAPHID=1"
        "ENABLE_IFACE_WEBUSB=0"
        "ENABLE_IFACE_CCID=1"
        "ENABLE_IFACE_KBDHID=0"
    )

    set(_private_defs
        "CBOR_NO_FLOATING_POINT"
        "CBOR_STATIC_DEFINE"
        "CBOR_PARSER_MAX_RECURSIONS=4"
        "USBD_PRODUCT_STRING=\"VeriKey\""
    )

    # Always wrap wait_for_user_presence (Fresh-Edge BTN_OK gate) and the assembled
    # applet dispatch entry points (CTAP + OpenPGP + PIV + OATH) so OLED confirmation
    # context matches 1:1 with the executing applet without modifying canokey-core or
    # duplicating transport frame reassembly / CCID packet peeking.
    set(_link_wraps
        "-Wl,--wrap=wait_for_user_presence"
        "-Wl,--wrap=ctap_process_cbor_stream_with_src"
        "-Wl,--wrap=ctap_process_cbor_stream_source_with_src"
        "-Wl,--wrap=ctap_process_apdu_with_src"
        "-Wl,--wrap=ctap_process_apdu_source_with_src"
        "-Wl,--wrap=openpgp_process_apdu_message"
        "-Wl,--wrap=openpgp_process_apdu"
        "-Wl,--wrap=piv_process_apdu_message"
        "-Wl,--wrap=piv_process_apdu"
        "-Wl,--wrap=oath_process_apdu"
    )
    if(_vk_enable_nfc EQUAL 1)
        list(APPEND _link_wraps "-Wl,--wrap=is_nfc")
    endif()

    set(VK_CANOKEY_GEN_DIR "${ARG_GEN_DIR}" PARENT_SCOPE)
    set(VK_CANOKEY_INCLUDE_DIRS "${_include_dirs}" PARENT_SCOPE)
    set(VK_CANOKEY_PUBLIC_DEFS "${_public_defs}" PARENT_SCOPE)
    set(VK_CANOKEY_PRIVATE_DEFS "${_private_defs}" PARENT_SCOPE)
    set(VK_CANOKEY_LINK_WRAPS "${_link_wraps}" PARENT_SCOPE)
endfunction()

# Convenience helper to apply canokey-core include paths, compile definitions,
# upstream warning relaxations, and linker wraps to an existing CMake target.
function(vk_canokey_configure_target TARGET_NAME)
    cmake_parse_arguments(ARG "" "GEN_DIR;CANOKEY_DIR;ENABLE_NFC" "" ${ARGN})

    vk_canokey_codegen(
        GEN_DIR "${ARG_GEN_DIR}"
        CANOKEY_DIR "${ARG_CANOKEY_DIR}"
        ENABLE_NFC "${ARG_ENABLE_NFC}"
    )

    get_target_property(_vk_target_type ${TARGET_NAME} TYPE)
    if(_vk_target_type STREQUAL "EXECUTABLE")
        target_include_directories(${TARGET_NAME} SYSTEM PRIVATE ${VK_CANOKEY_INCLUDE_DIRS})
        target_compile_definitions(${TARGET_NAME} PRIVATE ${VK_CANOKEY_PUBLIC_DEFS} ${VK_CANOKEY_PRIVATE_DEFS})
        target_link_libraries(${TARGET_NAME} PRIVATE ${VK_CANOKEY_LINK_WRAPS})
    else()
        target_include_directories(${TARGET_NAME} SYSTEM PUBLIC ${VK_CANOKEY_INCLUDE_DIRS})
        target_compile_definitions(${TARGET_NAME}
            PUBLIC  ${VK_CANOKEY_PUBLIC_DEFS}
            PRIVATE ${VK_CANOKEY_PRIVATE_DEFS}
        )
        target_link_libraries(${TARGET_NAME} INTERFACE ${VK_CANOKEY_LINK_WRAPS})
    endif()

    set_source_files_properties(${VK_CANOKEY_CORE_SRCS} PROPERTIES
        COMPILE_OPTIONS "${VK_CANOKEY_UPSTREAM_COMPILE_OPTIONS}"
    )
endfunction()
