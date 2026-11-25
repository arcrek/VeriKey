---
layout: home

hero:
  name: VeriKey Docs
  text: ESP32-S3 Hardware Security Key
  tagline: End-user guides, DIY hardware assembly, and technical internals for VeriKey FIDO2, OATH 2FA, OpenPGP, PIV, and signed Dual-OTA firmware.
  actions:
    - theme: brand
      text: Get Started
      link: /guide/getting-started
    - theme: alt
      text: Open Web Manager
      link: https://verikey.datnd.io.vn/

features:
  - title: First-Time Setup
    details: Connect your VeriKey over WebUSB in Chrome, Edge, or Brave and unlock a management session with a physical button press.
    link: /guide/getting-started
  - title: Passkeys & 2FA
    details: Manage discoverable FIDO2 passkeys, live 30-second TOTP & HOTP accounts, FIDO2 PINs, OATH passwords, and guided factory reset.
    link: /guide/passkeys-oath-pin
  - title: Firmware & Recovery
    details: Install Ed25519-signed Dual-OTA updates over WebUSB or recover via NVS-preserving WebSerial ROM bootloader flashing.
    link: /guide/firmware-and-recovery
  - title: DIY Build & BOM
    details: Build on a bare ESP32-S3-N16R8 devkit or wire the full OLED, 4-button, and battery hardware profile with verified GPIO maps.
    link: /diy/bom-and-wiring
  - title: Troubleshooting
    details: Fix Linux udev permissions, Windows driverless WinUSB binding, competing smart-card services, and ROM bootloader entry.
    link: /guide/troubleshooting
  - title: Architecture & Internals
    details: Explore VeriKey's dual-core CPU0/CPU1 isolation, cryptographic HAL, partition layout, deployment pipelines, and roadmap.
    link: /internals/system-architecture
---
