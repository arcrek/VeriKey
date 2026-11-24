#!/usr/bin/env python3
"""VeriKey Ed25519 OTA Firmware Signing Utility.

Matches components/verikey_usb/verikey_ota.c:
  ota_ed25519_verify(SHA256(verikey.bin), 32, sig[64], pubkey[32])

Usage:
  python3 scripts/sign_ota.py keygen --out .keys/ota-release.pem
  python3 scripts/sign_ota.py pubkey --key .keys/ota-release.pem
  python3 scripts/sign_ota.py sign --key .keys/ota-release.pem build_devkit/verikey.bin
  python3 scripts/sign_ota.py verify --pubkey <64-hex> build_devkit/verikey.bin build_devkit/verikey.bin.sig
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

    digest = hashlib.sha256(bin_path.read_bytes()).digest()
    sig = key.sign(digest)
    if len(sig) != 64:
        raise SystemExit(f"Unexpected Ed25519 signature length: {len(sig)}")

    # Self-verify before writing
    key.public_key().verify(sig, digest)
    sig_path.write_bytes(sig)
    print(f"Signed {bin_path} (sha256={digest.hex()[:16]}...) -> {sig_path} (64 bytes)")
    return 0


def cmd_verify(args: argparse.Namespace) -> int:
    try:
        pk_bytes = bytes.fromhex(args.pubkey)
    except ValueError as exc:
        raise SystemExit(f"Error: --pubkey is not valid hex ({exc}).") from exc
    if len(pk_bytes) != 32:
        raise SystemExit("Error: --pubkey must be 64 hex characters (32 bytes).")
    pk = Ed25519PublicKey.from_public_bytes(pk_bytes)
    digest = hashlib.sha256(Path(args.binary).read_bytes()).digest()
    sig = Path(args.signature).read_bytes()
    if len(sig) != 64:
        raise SystemExit(f"Error: signature must be 64 bytes (got {len(sig)}).")
    try:
        pk.verify(sig, digest)
    except InvalidSignature:
        print("INVALID Ed25519 signature!", file=sys.stderr)
        return 1
    print(f"OK: valid Ed25519 signature for {args.binary} (sha256={digest.hex()[:16]}...)")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description="VeriKey Ed25519 OTA signing tool")
    sub = parser.add_subparsers(dest="cmd", required=True)

    p_gen = sub.add_parser("keygen", help="Generate a new Ed25519 release signing key")
    p_gen.add_argument("--out", default=".keys/ota-release.pem", help="Output PEM path (chmod 0600)")
    p_gen.add_argument("--force", action="store_true", help="Overwrite existing key")
    p_gen.set_defaults(func=cmd_keygen)

    p_pub = sub.add_parser("pubkey", help="Print 64-hex Ed25519 public key")
    p_pub.add_argument("--key", default=".keys/ota-release.pem", help="Private key PEM path")
    p_pub.add_argument("--key-env", help="Environment variable holding Ed25519 PEM (for CI)")
    p_pub.set_defaults(func=cmd_pubkey)

    p_sign = sub.add_parser("sign", help="Sign SHA-256 digest of verikey.bin -> verikey.bin.sig")
    p_sign.add_argument("--key", default=".keys/ota-release.pem", help="Private key PEM path")
    p_sign.add_argument("--key-env", help="Environment variable holding Ed25519 PEM (for CI)")
    p_sign.add_argument("--out", help="Output .sig path (default: <binary>.sig)")
    p_sign.add_argument("binary", help="Path to ESP-IDF app .bin")
    p_sign.set_defaults(func=cmd_sign)

    p_ver = sub.add_parser("verify", help="Verify .bin + .sig against 64-hex public key")
    p_ver.add_argument("--pubkey", required=True, help="64-hex Ed25519 public key")
    p_ver.add_argument("binary", help="Path to ESP-IDF app .bin")
    p_ver.add_argument("signature", help="Path to 64-byte .sig")
    p_ver.set_defaults(func=cmd_verify)

    args = parser.parse_args()
    return args.func(args)


if __name__ == "__main__":
    raise SystemExit(main())
