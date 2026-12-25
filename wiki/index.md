---
layout: home

hero:
  name: VeriKey Docs
  text: Unified Multi-MCU Hardware Security Key
  tagline: End-user guides, DIY modular hardware assembly, and technical internals for VeriKey on STM32U585 (Zephyr + TF-M Hardware RoT) and ESP32-S3 with hybrid OLED, PN7160 NFC, and signed Dual-OTA firmware.
  image:
    light: /logo-light.svg
    dark: /logo-dark.svg
    alt: VeriKey Keystone Monogram v2.0
  actions:
    - theme: brand
      text: Get Started
      link: /guide/getting-started
    - theme: alt
      text: Open Web Manager
      link: https://verikey.datnd.io.vn/

features:
  - title: First-Time Setup
    details: Connect your VeriKey over WebUSB in Chrome, Edge, or Brave and unlock a management session with a physical Fresh-Edge BTN_OK press.
    link: /guide/getting-started
  - title: Passkeys & 2FA
    details: Manage discoverable FIDO2 passkeys, live 30-second TOTP & HOTP accounts, FIDO2 PINs, OATH passwords, and guided factory reset across USB-C and optional NFC.
    link: /guide/passkeys-oath-pin
  - title: Multi-MCU Firmware & Recovery
    details: Install domain-separated Ed25519-signed Dual-OTA updates over WebUSB, recover ESP32-S3 via NVS-preserving WebSerial, or flash STM32U585 via WebDFU and SWD TF-M provisioning.
    link: /guide/firmware-and-recovery
  - title: DIY Build & Modular BOM
    details: Build headless on STM32U585 or ESP32-S3, or add boot-probed 0.92" OLED, navigation buttons, NXP PN7160 NFC, and optional OPTIGA Trust M seams.
    link: /diy/bom-and-wiring
  - title: Troubleshooting
    details: Fix Linux udev permissions, Windows driverless WinUSB binding, competing smart-card services, and ROM bootloader / DFU entry.
    link: /guide/troubleshooting
  - title: Architecture & Internals
    details: Explore VeriKey's SDK-agnostic pure-C core, Arm TrustZone TF-M Hardware RoT, hybrid module bus isolation, deployment pipelines, and roadmap.
    link: /internals/system-architecture
---
