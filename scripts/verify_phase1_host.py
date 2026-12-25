#!/usr/bin/env python3
"""
VeriKey Host Bench Verification Script

Checks over native USB OTG:
  1. USB Composite enumeration (VID:PID 0x20A0:0x42D4 default)
  2. CTAPHID INIT / PING / GetInfo (verifying ES256 -7 and EdDSA -8 algorithms)
  3. CCID Smart Card ATR, OpenPGP v3.4 SELECT, PIV SELECT, and admin AID rejection (0x6A82)
  4. Optional WebUSB OTA_INFO (0x30) 76-byte v2 capability & preset check (--check-ota-info)
  5. Optional interactive FIDO2 MakeCredential / GetAssertion (--test-fido2)

Dependencies (optional per check):
  pip install fido2 pyscard pyusb
"""

import argparse
import os
import struct
import sys

DEFAULT_VID = 0x20A0
DEFAULT_PID = 0x42D4

OPENPGP_AID = bytes.fromhex("D27600012401")
PIV_AID = bytes.fromhex("A000000308000010000100")
OATH_AID = bytes.fromhex("A0000005272101")
ADMIN_AID_CANOKEY = bytes.fromhex("F000000000")
ADMIN_AID_ALT = bytes.fromhex("A00000084700000001")

WEBUSB_ITF_NUM = 2
WEBUSB_REQ_OTA_INFO = 0x30
OTA_INFO_V1_LEN = 40
OTA_INFO_V2_LEN = 76

MCU_NAMES = {
    0x01: "ESP32-S3",
    0x02: "STM32U585",
}

OTA_FMT_NAMES = {
    0x01: "ESP_IDF",
    0x02: "MCUBOOT",
}

FEATURE_BITS = [
    (1 << 0, "OLED"),
    (1 << 1, "NAV_BUTTONS"),
    (1 << 2, "NFC_PN7160"),
    (1 << 3, "OPTIGA_TRUSTM"),
    (1 << 4, "STM32_TFM_ROT"),
]


def format_features(mask: int) -> str:
    names = [name for bit, name in FEATURE_BITS if mask & bit]
    return ",".join(names) if names else "none"


def parse_ota_info_v2(raw: bytes) -> dict:
    """Parse and validate a 76-byte OTA_INFO (0x30) v2 payload."""
    if len(raw) != OTA_INFO_V2_LEN:
        raise ValueError(f"Expected {OTA_INFO_V2_LEN} bytes for OTA_INFO v2, got {len(raw)}")
    running_slot, sig_required, max_chunk, part_size = struct.unpack_from("<BBHI", raw, 0)
    fw_version = raw[8:40].split(b"\x00", 1)[0].decode("ascii", errors="replace")
    ext_version, mcu_id, ota_format, flags, compiled, detected = struct.unpack_from("<BBBBII", raw, 40)
    board_preset = raw[52:76].split(b"\x00", 1)[0].decode("ascii", errors="replace")
    if ext_version != 0x02:
        raise ValueError(f"Unexpected OTA_INFO ext_version=0x{ext_version:02X} (expected 0x02)")
    if mcu_id not in MCU_NAMES:
        raise ValueError(f"Unknown mcu_id=0x{mcu_id:02X}")
    if ota_format not in OTA_FMT_NAMES:
        raise ValueError(f"Unknown ota_format=0x{ota_format:02X}")
    if not board_preset:
        raise ValueError("Empty board_preset in OTA_INFO v2")
    return {
        "running_slot": running_slot,
        "sig_required": bool(sig_required),
        "max_chunk": max_chunk,
        "part_size": part_size,
        "fw_version": fw_version,
        "ext_version": ext_version,
        "mcu_id": mcu_id,
        "mcu_name": MCU_NAMES[mcu_id],
        "ota_format": ota_format,
        "ota_format_name": OTA_FMT_NAMES[ota_format],
        "flags": flags,
        "compiled_features": compiled,
        "detected_features": detected,
        "board_preset": board_preset,
    }


def check_ota_info(vid: int, pid: int) -> str:
    try:
        import usb.core
        import usb.util
    except ImportError:
        print("[SKIP] pyusb not installed (pip install pyusb)")
        return "SKIP"

    dev = usb.core.find(idVendor=vid, idProduct=pid)
    if dev is None:
        print(f"[FAIL] No USB device found matching {vid:04X}:{pid:04X} for WebUSB OTA_INFO")
        return "FAIL"

    try:
        # Device-to-Host | Vendor | Interface (0x80 | 0x40 | 0x01 = 0xC1)
        data = bytes(dev.ctrl_transfer(0xC1, WEBUSB_REQ_OTA_INFO, 0, WEBUSB_ITF_NUM, OTA_INFO_V2_LEN, timeout=2000))
        info = parse_ota_info_v2(data)
    except Exception as exc:
        print(f"[FAIL] WebUSB OTA_INFO (0x30) v2 check failed: {exc}")
        return "FAIL"
    finally:
        try:
            usb.util.dispose_resources(dev)
        except Exception:
            pass

    print(
        f"[PASS] WebUSB OTA_INFO v2 (76B): mcu={info['mcu_name']} (0x{info['mcu_id']:02X}), "
        f"format={info['ota_format_name']}, preset={info['board_preset']!r}, "
        f"slot={info['running_slot']}, sig_required={info['sig_required']}, "
        f"fw={info['fw_version']!r}, max_chunk={info['max_chunk']}, part_size={info['part_size']}"
    )
    print(
        f"       compiled_features=0x{info['compiled_features']:08X} ({format_features(info['compiled_features'])}), "
        f"detected_features=0x{info['detected_features']:08X} ({format_features(info['detected_features'])})"
    )
    return "PASS"


def check_ctaphid(vid: int, pid: int) -> str:
    try:
        from fido2.hid import CtapHidDevice
        from fido2.ctap2 import Ctap2
    except ImportError:
        print("[SKIP] python-fido2 not installed (pip install fido2)")
        return "SKIP"

    devices = [
        d for d in CtapHidDevice.list_devices()
        if d.descriptor.vid == vid and d.descriptor.pid == pid
    ]
    if not devices:
        print(f"[FAIL] No CTAPHID device found matching {vid:04X}:{pid:04X}")
        if sys.platform == "win32":
            try:
                import ctypes
                if not ctypes.windll.shell32.IsUserAnAdmin():
                    print("       HINT: On Windows, raw FIDO2 HID access requires running PowerShell/CMD as Administrator.")
            except Exception:
                pass
        return "FAIL"

    dev = devices[0]
    try:
        print(f"[PASS] CTAPHID enumerated: {dev.descriptor.product_name} ({vid:04X}:{pid:04X})")
        ctap2 = Ctap2(dev)
        info = ctap2.get_info()
        print(f"       CTAP versions: {info.versions}")
        algs = [a.get("alg") for a in (info.algorithms or [])]
        print(f"       Supported COSE algs: {algs}")
        if -7 not in algs or -8 not in algs:
            print("[FAIL] Expected both ES256 (-7) and EdDSA (-8) in CTAP2 GetInfo")
            return "FAIL"
        print("[PASS] CTAP2 GetInfo advertises ES256 (-7) and EdDSA (-8)")
        return "PASS"
    finally:
        try:
            dev.close()
        except Exception:
            pass


def select_aid(conn, aid: bytes):
    apdu = [0x00, 0xA4, 0x04, 0x00, len(aid)] + list(aid) + [0x00]
    data, sw1, sw2 = conn.transmit(apdu)
    return data, (sw1 << 8) | sw2


def check_ccid() -> str:
    try:
        from smartcard.System import readers
    except ImportError:
        print("[SKIP] pyscard not installed (pip install pyscard)")
        return "SKIP"

    rdrs = [r for r in readers() if "VeriKey" in str(r) or "CanoKey" in str(r)]
    if not rdrs:
        rdrs = readers()
    if not rdrs:
        print("[FAIL] No PC/SC CCID readers found (is pcscd / Smart Card service running?)")
        return "FAIL"

    rdr = rdrs[0]
    print(f"[PASS] CCID reader attached: {rdr}")
    conn = rdr.createConnection()
    conn.connect()
    atr = bytes(conn.getATR()).hex().upper()
    print(f"       ATR: {atr}")

    ok = True
    for name, aid in [("OpenPGP", OPENPGP_AID), ("PIV", PIV_AID), ("OATH", OATH_AID)]:
        _, sw = select_aid(conn, aid)
        if sw == 0x9000:
            print(f"[PASS] SELECT {name} -> 0x9000")
        else:
            print(f"[FAIL] SELECT {name} -> 0x{sw:04X}")
            ok = False

    for name, aid in [("Admin(F000000000)", ADMIN_AID_CANOKEY), ("Admin(A00000084700000001)", ADMIN_AID_ALT)]:
        _, sw = select_aid(conn, aid)
        if sw == 0x6A82:
            print(f"[PASS] SELECT {name} rejected -> 0x6A82 (admin disabled)")
        else:
            print(f"[FAIL] SELECT {name} returned 0x{sw:04X} (expected 0x6A82)")
            ok = False

    conn.disconnect()
    return "PASS" if ok else "FAIL"


def test_fido2_e2e(vid: int, pid: int, pin: str | None) -> str:
    try:
        from fido2.hid import CtapHidDevice
        from fido2.ctap2 import Ctap2
        from fido2.ctap2.pin import ClientPin
    except ImportError:
        print("[SKIP] python-fido2 not installed")
        return "SKIP"

    devices = [
        d for d in CtapHidDevice.list_devices()
        if d.descriptor.vid == vid and d.descriptor.pid == pid
    ]
    if not devices:
        print(f"[FAIL] No CTAPHID device found matching {vid:04X}:{pid:04X}")
        return "FAIL"

    dev = devices[0]
    try:
        ctap2 = Ctap2(dev)
        info = ctap2.get_info()
        print(f"[INFO] options={info.options}, pin_uv_protocols={info.pin_uv_protocols}")

        client_pin = ClientPin(ctap2)
        print("[STEP 1] Calling ClientPin.get_key_agreement()...")
        _ = client_pin._get_shared_secret()
        print(f"[PASS] ECDH shared secret established (protocol={client_pin.protocol.VERSION})")

        if info.options.get("clientPin"):
            retries, _ = client_pin.get_pin_retries()
            print(f"[INFO] clientPin already set (retries={retries})")
            if pin:
                print("[STEP 2] Calling get_pin_token()...")
                _ = client_pin.get_pin_token(pin)
                print("[PASS] get_pin_token succeeded")
        elif pin:
            print("[STEP 2] Setting test ClientPIN...")
            client_pin.set_pin(pin)
            print("[PASS] set_pin succeeded")
            _ = client_pin.get_pin_token(pin)
            print("[PASS] get_pin_token succeeded")

        for alg_name, alg_id in [("ES256", -7), ("EdDSA", -8)]:
            cdh = os.urandom(32)
            rp = {"id": "verikey.test", "name": "VeriKey Test"}
            user = {"id": f"test-user-{alg_name}".encode(), "name": f"{alg_name}@verikey.test"}
            pin_param = None
            if pin:
                tok = client_pin.get_pin_token(pin)
                pin_param = client_pin.protocol.authenticate(tok, cdh)

            print(f"[STEP 3/{alg_name}] Calling MakeCredential ({alg_name} {alg_id}) — press BTN_OK now...")
            att = ctap2.make_credential(
                cdh,
                rp,
                user,
                [{"type": "public-key", "alg": alg_id}],
                pin_uv_protocol=client_pin.protocol.VERSION if pin_param else None,
                pin_uv_param=pin_param,
            )
            cred_id = att.auth_data.credential_data.credential_id
            pub_key = att.auth_data.credential_data.public_key
            print(f"[PASS] MakeCredential ({alg_name}) succeeded! cred_id={cred_id.hex()[:32]}...")

            cdh2 = os.urandom(32)
            pin_param2 = None
            if pin:
                tok2 = client_pin.get_pin_token(pin)
                pin_param2 = client_pin.protocol.authenticate(tok2, cdh2)
            print(f"[STEP 4/{alg_name}] Calling GetAssertion ({alg_name} {alg_id}) — press BTN_OK now...")
            asrt = ctap2.get_assertion(
                "verikey.test",
                cdh2,
                [{"type": "public-key", "id": cred_id}],
                pin_uv_protocol=client_pin.protocol.VERSION if pin_param2 else None,
                pin_uv_param=pin_param2,
            )
            print(f"[PASS] GetAssertion ({alg_name}) succeeded! sig_len={len(asrt.signature)}")
            try:
                asrt.verify(cdh2, pub_key)
                print(f"[PASS] Cryptographic signature verification ({alg_name}) PASSED!")
            except Exception as e:
                print(f"[FAIL] Cryptographic signature verification ({alg_name}) FAILED: {e}")
                return "FAIL"
        return "PASS"
    finally:
        try:
            dev.close()
        except Exception:
            pass


def main() -> int:
    parser = argparse.ArgumentParser(description="VeriKey Host Bench Verification")
    parser.add_argument("--vid", type=lambda x: int(x, 0), default=DEFAULT_VID)
    parser.add_argument("--pid", type=lambda x: int(x, 0), default=DEFAULT_PID)
    parser.add_argument("--test-fido2", action="store_true",
                        help="Run interactive FIDO2 ClientPIN + MakeCredential + GetAssertion test")
    parser.add_argument("--check-ota-info", action="store_true",
                        help="Validate 76-byte WebUSB OTA_INFO (0x30) v2 payload over EP0")
    parser.add_argument("--pin", default=None, help="Optional ClientPIN for --test-fido2")
    args = parser.parse_args()

    print(f"VeriKey Host Verification (target VID:PID = 0x{args.vid:04X}:0x{args.pid:04X})")
    results = []

    if args.test_fido2:
        results.append(test_fido2_e2e(args.vid, args.pid, args.pin))
        if args.check_ota_info:
            results.append(check_ota_info(args.vid, args.pid))
    else:
        results.append(check_ctaphid(args.vid, args.pid))
        results.append(check_ccid())
        if args.check_ota_info:
            results.append(check_ota_info(args.vid, args.pid))

    if "FAIL" in results:
        print("\nVERIFICATION FAILED")
        return 1
    if "SKIP" in results:
        print("\nVERIFICATION INCOMPLETE (install missing deps: pip install fido2 pyscard pyusb)")
        return 2
    print("\nALL CHECKS PASSED")
    return 0


if __name__ == "__main__":
    sys.exit(main())
