# VeriKey Pure-C Core Source & Include Definitions
#
# Consumed by ESP-IDF (firmware/ports/esp32s3), Zephyr (firmware/ports/stm32u585),
# and Linux host-sim (firmware/host_sim).

set(VK_CORE_DIR "${CMAKE_CURRENT_LIST_DIR}")

set(VK_CORE_INCLUDE_DIRS
    "${VK_CORE_DIR}/include"
    "${VK_CORE_DIR}/usb"
)

set(VK_CORE_CRYPTO_SRCS
    "${VK_CORE_DIR}/crypto/ed25519_standalone.c"
    "${VK_CORE_DIR}/crypto/vk_envelope.c"
)

set(VK_CORE_CANOKEY_SRCS
    "${VK_CORE_DIR}/canokey/vk_device_port.c"
    "${VK_CORE_DIR}/canokey/vk_applet_hooks.c"
    "${VK_CORE_DIR}/canokey/vk_lfs_core.c"
)

set(VK_CORE_USB_SRCS
    "${VK_CORE_DIR}/usb/usb_proto_ctaphid.c"
    "${VK_CORE_DIR}/usb/usb_proto_ccid.c"
    "${VK_CORE_DIR}/usb/usb_proto_webusb.c"
    "${VK_CORE_DIR}/usb/usb_proto_ota.c"
)

set(VK_CORE_UI_SRCS
    "${VK_CORE_DIR}/ui/vk_hw_cfg.c"
    "${VK_CORE_DIR}/ui/vk_ui_manager.c"
)

set(VK_CORE_ALL_SRCS
    ${VK_CORE_CRYPTO_SRCS}
    ${VK_CORE_CANOKEY_SRCS}
    ${VK_CORE_USB_SRCS}
    ${VK_CORE_UI_SRCS}
)
