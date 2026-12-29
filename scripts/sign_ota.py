#!/usr/bin/env python3
"""VeriKey Ed25519 OTA v2 Domain-Separated Firmware Signing Utility.

Matches firmware/core/usb/usb_proto_ota.c (vk_ota_compute_v2_digest):
  preimage = b"VeriKey-OTA-v2" (14B) || mcu_id (1B) || ota_format (1B)
             || board_preset[24] (24B ASCII, NUL-padded) || SHA256(bin) (32B)
  domain_digest = SHA256(preimage) (32B)
  vk_ed25519_verify(domain_digest, 32, sig[64], pubkey[32])

Usage:
  python3 scripts/sign_ota.py keygen --out .keys/ota-release.pem
  python3 scripts/sign_ota.py pubkey --key .keys/ota-release.pem
  python3 scripts/sign_ota.py sign --key .keys/ota-release.pem \
      --mcu esp32s3 --format esp-idf --preset esp32s3-headless \
      firmware/ports/esp32s3/build_devkit/verikey.bin
  python3 scripts/sign_ota.py verify --pubkey <64-hex> \
      --mcu esp32s3 --format esp-idf --preset esp32s3-headless \
      firmware/ports/esp32s3/build_devkit/verikey.bin \
      firmware/ports/esp32s3/build_devkit/verikey.bin.sig
"""

from __future__ import annotations

import argparse
import hashlib
import os
import stat
import sys
from pathlib import Path

from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric.ed25519 import (
    Ed25519PrivateKey,
    Ed25519PublicKey,
)

OTA_SIG_DOMAIN_V2 = b"VeriKey-OTA-v2"
OTA_BOARD_PRESET_LEN = 24

MCU_IDS: dict[str, int] = {
    "esp32s3": 0x01,
    "stm32u585": 0x02,
}

OTA_FORMAT_IDS: dict[str, int] = {
    "esp-idf": 0x01,
    "mcuboot": 0x02,
}


def compute_ota_v2_digest(
    image_bytes: bytes,
    mcu: str,
    ota_format: str,
    board_preset: str,
) -> tuple[bytes, bytes]:
    """Return (image_sha256, domain_digest) matching vk_ota_compute_v2_digest()."""
    if mcu not in MCU_IDS:
        raise SystemExit(f"Error: unsupported --mcu '{mcu}' (expected: {', '.join(MCU_IDS)}).")
    if ota_format not in OTA_FORMAT_IDS:
        raise SystemExit(
            f"Error: unsupported --format '{ota_format}' (expected: {', '.join(OTA_FORMAT_IDS)})."
        )
    try:
        preset_raw = board_preset.encode("ascii")
    except UnicodeEncodeError as exc:
        raise SystemExit(f"Error: --preset must be pure ASCII ({exc}).") from exc
    if not preset_raw or b"\x00" in preset_raw or len(preset_raw) > OTA_BOARD_PRESET_LEN:
        raise SystemExit(
            f"Error: --preset must be 1..{OTA_BOARD_PRESET_LEN} printable ASCII bytes without NUL."
        )

    preset_padded = preset_raw.ljust(OTA_BOARD_PRESET_LEN, b"\x00")
    image_sha256 = hashlib.sha256(image_bytes).digest()
    preimage = (
        OTA_SIG_DOMAIN_V2
        + bytes([MCU_IDS[mcu], OTA_FORMAT_IDS[ota_format]])
        + preset_padded
        + image_sha256
    )
    assert len(preimage) == 72, f"Expected 72-byte OTA v2 preimage, got {len(preimage)}"
    domain_digest = hashlib.sha256(preimage).digest()
    return image_sha256, domain_digest


def pubkey_hex(pk: Ed25519PublicKey) -> str:
    raw = pk.public_bytes(
        encoding=serialization.Encoding.Raw,
        format=serialization.PublicFormat.Raw,
    )
    return raw.hex()


def load_private_key(path: Path | None, env_var: str | None = None) -> Ed25519PrivateKey:
    if env_var:
        pem_str = os.environ.get(env_var, "").strip()
        if not pem_str:
            raise SystemExit(f"Error: environment variable {env_var} is empty or unset.")
        raw_pem = pem_str.encode("utf-8")
    elif path is not None:
        raw_pem = path.read_bytes()
    else:
        raise SystemExit("Error: specify --key or --key-env.")
    key = serialization.load_pem_private_key(raw_pem, password=None)
    if not isinstance(key, Ed25519PrivateKey):
        raise SystemExit("Error: provided key is not an Ed25519 private key.")
    return key


def cmd_keygen(args: argparse.Namespace) -> int:
    out = Path(args.out)
    if out.exists() and not args.force:
        raise SystemExit(f"Error: {out} already exists (pass --force to overwrite).")
    out.parent.mkdir(parents=True, exist_ok=True)
    key = Ed25519PrivateKey.generate()
    pem = key.private_bytes(
        encoding=serialization.Encoding.PEM,
        format=serialization.PrivateFormat.PKCS8,
        encryption_algorithm=serialization.NoEncryption(),
    )
    fd = os.open(out, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(fd, "wb") as f:
        f.write(pem)
    os.chmod(out, stat.S_IRUSR | stat.S_IWUSR)
    print(pubkey_hex(key.public_key()))
    return 0


def cmd_pubkey(args: argparse.Namespace) -> int:
    key = load_private_key(Path(args.key) if not args.key_env else None, args.key_env)
    print(pubkey_hex(key.public_key()))
    return 0


def cmd_sign(args: argparse.Namespace) -> int:
    key = load_private_key(Path(args.key) if not args.key_env else None, args.key_env)
    bin_path = Path(args.binary)
    sig_path = Path(args.out) if args.out else bin_path.with_name(bin_path.name + ".sig")

    image_sha256, domain_digest = compute_ota_v2_digest(
        bin_path.read_bytes(), args.mcu, args.format, args.preset
    )
    sig = key.sign(domain_digest)
    if len(sig) != 64:
        raise SystemExit(f"Unexpected Ed25519 signature length: {len(sig)}")

    # Self-verify before writing
    key.public_key().verify(sig, domain_digest)
    sig_path.write_bytes(sig)
    print(
        f"Signed {bin_path} (v2 mcu={args.mcu} fmt={args.format} preset={args.preset} "
        f"sha256={image_sha256.hex()[:16]}...) -> {sig_path} (64 bytes)"
    )
    return 0


def cmd_verify(args: argparse.Namespace) -> int:
    try:
        pk_bytes = bytes.fromhex(args.pubkey)
    except ValueError as exc:
        raise SystemExit(f"Error: --pubkey is not valid hex ({exc}).") from exc
    if len(pk_bytes) != 32:
        raise SystemExit("Error: --pubkey must be 64 hex characters (32 bytes).")
    pk = Ed25519PublicKey.from_public_bytes(pk_bytes)
    image_sha256, domain_digest = compute_ota_v2_digest(
        Path(args.binary).read_bytes(), args.mcu, args.format, args.preset
    )
    sig = Path(args.signature).read_bytes()
    if len(sig) != 64:
        raise SystemExit(f"Error: signature must be 64 bytes (got {len(sig)}).")
    try:
        pk.verify(sig, domain_digest)
    except InvalidSignature:
        print("INVALID Ed25519 signature!", file=sys.stderr)
        return 1
    print(
        f"OK: valid Ed25519 OTA v2 signature for {args.binary} "
        f"(mcu={args.mcu} fmt={args.format} preset={args.preset} sha256={image_sha256.hex()[:16]}...)"
    )
    return 0


def _add_target_args(parser: argparse.ArgumentParser) -> None:
    parser.add_argument(
        "--mcu",
        choices=tuple(MCU_IDS.keys()),
        default="esp32s3",
        help="Target MCU identifier bound into OTA v2 domain digest (default: esp32s3)",
    )
    parser.add_argument(
        "--format",
        choices=tuple(OTA_FORMAT_IDS.keys()),
        default="esp-idf",
        help="Target OTA image format bound into OTA v2 domain digest (default: esp-idf)",
    )
    parser.add_argument(
        "--preset",
        default="esp32s3",
        help="Target board_preset (1..24 ASCII bytes) bound into OTA v2 domain digest (default: esp32s3)",
    )


def main() -> int:
    parser = argparse.ArgumentParser(description="VeriKey Ed25519 OTA v2 signing tool")
    sub = parser.add_subparsers(dest="cmd", required=True)

    p_gen = sub.add_parser("keygen", help="Generate a new Ed25519 release signing key")
    p_gen.add_argument("--out", default=".keys/ota-release.pem", help="Output PEM path (chmod 0600)")
    p_gen.add_argument("--force", action="store_true", help="Overwrite existing key")
    p_gen.set_defaults(func=cmd_keygen)

    p_pub = sub.add_parser("pubkey", help="Print 64-hex Ed25519 public key")
    p_pub.add_argument("--key", default=".keys/ota-release.pem", help="Private key PEM path")
    p_pub.add_argument("--key-env", help="Environment variable holding Ed25519 PEM (for CI)")
    p_pub.set_defaults(func=cmd_pubkey)

    p_sign = sub.add_parser("sign", help="Sign OTA v2 domain-separated digest -> <binary>.sig")
    p_sign.add_argument("--key", default=".keys/ota-release.pem", help="Private key PEM path")
    p_sign.add_argument("--key-env", help="Environment variable holding Ed25519 PEM (for CI)")
    p_sign.add_argument("--out", help="Output .sig path (default: <binary>.sig)")
    _add_target_args(p_sign)
    p_sign.add_argument("binary", help="Path to firmware OTA .bin")
    p_sign.set_defaults(func=cmd_sign)

    p_ver = sub.add_parser("verify", help="Verify OTA v2 .bin + .sig against 64-hex public key")
    p_ver.add_argument("--pubkey", required=True, help="64-hex Ed25519 public key")
    _add_target_args(p_ver)
    p_ver.add_argument("binary", help="Path to firmware OTA .bin")
    p_ver.add_argument("signature", help="Path to 64-byte .sig")
    p_ver.set_defaults(func=cmd_verify)

    args = parser.parse_args()
    return args.func(args)


if __name__ == "__main__":
    raise SystemExit(main())
