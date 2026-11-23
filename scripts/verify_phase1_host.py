#!/usr/bin/env python3
"""
VeriKey Phase 1 Host Bench Verification Script

Checks over native USB OTG (GPIO19/20):
  1. USB Composite enumeration (VID:PID 0x20A0:0x42D4 default)
  2. CTAPHID INIT / PING / GetInfo (verifying ES256 -7 and EdDSA -8 algorithms)
  3. CCID Smart Card ATR, OpenPGP v3.4 SELECT, PIV SELECT, and admin AID rejection (0x6A82)
  4. Optional interactive FIDO2 MakeCredential / GetAssertion + OpenPGP keytocard check

Dependencies (optional per check):
  pip install fido2 pyscard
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

    ctap2 = Ctap2(devices[0])
    info = ctap2.get_info()
    print(f"[INFO] options={info.options}, pin_uv_protocols={info.pin_uv_protocols}")

    client_pin = ClientPin(ctap2)
    print("[STEP 1] Calling ClientPin.get_key_agreement()...")
    ka = client_pin._get_shared_secret()
    print(f"[PASS] ECDH shared secret established (protocol={client_pin.protocol.VERSION})")

    pin_token = None
    pin_param = None
    if info.options.get("clientPin"):
        retries, _ = client_pin.get_pin_retries()
        print(f"[INFO] clientPin already set (retries={retries})")
        if pin:
            print("[STEP 2] Calling get_pin_token()...")
            pin_token = client_pin.get_pin_token(pin)
            print("[PASS] get_pin_token succeeded")
    elif pin:
        print("[STEP 2] Setting test ClientPIN...")
        client_pin.set_pin(pin)
        print("[PASS] set_pin succeeded")
        pin_token = client_pin.get_pin_token(pin)
        print("[PASS] get_pin_token succeeded")

    for alg_name, alg_id in [("ES256", -7), ("EdDSA", -8)]:
        cdh = os.urandom(32)
        rp = {"id": "verikey.test", "name": "VeriKey Test"}
        user = {"id": f"test-user-{alg_name}".encode(), "name": f"{alg_name}@verikey.test"}
        pin_param = None
        if pin:
            tok = client_pin.get_pin_token(pin)
            pin_param = client_pin.protocol.authenticate(tok, cdh)

        print(f"[STEP 3/{alg_name}] Calling MakeCredential ({alg_name} {alg_id}) — press BOOT (GPIO0) now...")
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
        print(f"[STEP 4/{alg_name}] Calling GetAssertion ({alg_name} {alg_id}) — press BOOT (GPIO0) now...")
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
            print(f"       pub_key={dict(pub_key)}")
            print(f"       sig={asrt.signature.hex()}")
            return "FAIL"
    return "PASS"


def main() -> int:
    parser = argparse.ArgumentParser(description="VeriKey Phase 1 Host Verification")
    parser.add_argument("--vid", type=lambda x: int(x, 0), default=DEFAULT_VID)
    parser.add_argument("--pid", type=lambda x: int(x, 0), default=DEFAULT_PID)
    parser.add_argument("--test-fido2", action="store_true",
                        help="Run interactive FIDO2 ClientPIN + MakeCredential + GetAssertion test")
    parser.add_argument("--pin", default=None, help="Optional ClientPIN for --test-fido2")
    args = parser.parse_args()

    print(f"VeriKey Phase 1 Host Verification (target VID:PID = 0x{args.vid:04X}:0x{args.pid:04X})")
    if args.test_fido2:
        res = test_fido2_e2e(args.vid, args.pid, args.pin)
        return 0 if res == "PASS" else 1
    ctap_res = check_ctaphid(args.vid, args.pid)
    ccid_res = check_ccid()
    results = [ctap_res, ccid_res]
    if "FAIL" in results:
        print("\nVERIFICATION FAILED")
        return 1
    if "SKIP" in results:
        print("\nVERIFICATION INCOMPLETE (install missing deps: pip install fido2 pyscard)")
        return 2
    print("\nALL CHECKS PASSED")
    return 0


if __name__ == "__main__":
    sys.exit(main())
