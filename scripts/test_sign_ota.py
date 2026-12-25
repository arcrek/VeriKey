#!/usr/bin/env python3
"""Unit and CLI contract tests for scripts/sign_ota.py.

Verifies Ed25519 key generation permissions, pubkey extraction (--key / --key-env),
OTA v2 domain-separated digest signing matching firmware/core/usb/usb_proto_ota.c,
cross-MCU/cross-preset/cross-format rejection, and fail-closed validation.
"""

from __future__ import annotations

import hashlib
import io
import os
import stat
import sys
import tempfile
import unittest
from contextlib import nullcontext, redirect_stderr, redirect_stdout
from pathlib import Path
from unittest import mock

from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric import ec

SCRIPTS_DIR = Path(__file__).resolve().parent
if str(SCRIPTS_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPTS_DIR))

import sign_ota  # noqa: E402


def run_cli(argv: list[str], env: dict[str, str] | None = None) -> tuple[int, str, str]:
    stdout = io.StringIO()
    stderr = io.StringIO()
    patch_env = mock.patch.dict(os.environ, env, clear=False) if env is not None else nullcontext()
    with patch_env, mock.patch.object(sys, "argv", ["sign_ota.py", *argv]):
        with redirect_stdout(stdout), redirect_stderr(stderr):
            try:
                rc = sign_ota.main()
            except SystemExit as exc:
                code = exc.code
                if code is None:
                    rc = 0
                elif isinstance(code, int):
                    rc = code
                else:
                    stderr.write(str(code))
                    rc = 1
    return rc, stdout.getvalue(), stderr.getvalue()


class SignOtaCliTests(unittest.TestCase):
    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory(prefix="verikey-sign-ota-")
        self.tmp_path = Path(self._tmp.name)

    def tearDown(self) -> None:
        self._tmp.cleanup()

    def test_keygen_creates_0600_key_and_refuses_overwrite_without_force(self) -> None:
        key_path = self.tmp_path / "keys" / "ota-release.pem"
        rc, out, err = run_cli(["keygen", "--out", str(key_path)])
        self.assertEqual(rc, 0, err)
        pub_hex = out.strip()
        self.assertEqual(len(pub_hex), 64)
        bytes.fromhex(pub_hex)

        mode = stat.S_IMODE(key_path.stat().st_mode)
        self.assertEqual(mode, 0o600)

        # Second keygen without --force must fail and preserve original key
        original_pem = key_path.read_bytes()
        rc2, _, err2 = run_cli(["keygen", "--out", str(key_path)])
        self.assertNotEqual(rc2, 0)
        self.assertIn("already exists", err2)
        self.assertEqual(key_path.read_bytes(), original_pem)

        # --force overwrites with a fresh keypair
        rc3, out3, err3 = run_cli(["keygen", "--out", str(key_path), "--force"])
        self.assertEqual(rc3, 0, err3)
        self.assertNotEqual(out3.strip(), pub_hex)
        self.assertEqual(stat.S_IMODE(key_path.stat().st_mode), 0o600)

    def test_sign_and_verify_roundtrip_via_file_and_key_env(self) -> None:
        key_path = self.tmp_path / "ota.pem"
        rc, pub_out, _ = run_cli(["keygen", "--out", str(key_path)])
        self.assertEqual(rc, 0)
        pub_hex = pub_out.strip()

        # pubkey via --key and --key-env must match keygen output
        rc_pub_file, pub_file_out, _ = run_cli(["pubkey", "--key", str(key_path)])
        self.assertEqual(rc_pub_file, 0)
        self.assertEqual(pub_file_out.strip(), pub_hex)

        pem_text = key_path.read_text(encoding="utf-8")
        rc_pub_env, pub_env_out, _ = run_cli(
            ["pubkey", "--key-env", "TEST_OTA_PEM"],
            env={"TEST_OTA_PEM": pem_text},
        )
        self.assertEqual(rc_pub_env, 0)
        self.assertEqual(pub_env_out.strip(), pub_hex)

        # Sign firmware binary via --key-env (CI path)
        bin_path = self.tmp_path / "verikey.bin"
        bin_data = b"\xe9\x00\x00\x00" + os.urandom(4096)
        bin_path.write_bytes(bin_data)
        sig_path = self.tmp_path / "verikey.bin.sig"

        rc_sign, sign_out, sign_err = run_cli(
            [
                "sign",
                "--key-env",
                "TEST_OTA_PEM",
                "--mcu",
                "esp32s3",
                "--format",
                "esp-idf",
                "--preset",
                "esp32s3-headless",
                str(bin_path),
            ],
            env={"TEST_OTA_PEM": pem_text},
        )
        self.assertEqual(rc_sign, 0, sign_err)
        self.assertTrue(sig_path.exists())
        sig_bytes = sig_path.read_bytes()
        self.assertEqual(len(sig_bytes), 64)
        self.assertIn(hashlib.sha256(bin_data).hexdigest()[:16], sign_out)

        # Verify succeeds with matching target domain & pubkey
        rc_ver, ver_out, ver_err = run_cli(
            [
                "verify",
                "--pubkey",
                pub_hex,
                "--mcu",
                "esp32s3",
                "--format",
                "esp-idf",
                "--preset",
                "esp32s3-headless",
                str(bin_path),
                str(sig_path),
            ]
        )
        self.assertEqual(rc_ver, 0, ver_err)
        self.assertIn("OK: valid Ed25519 OTA v2 signature", ver_out)

        # Confirm signature is over exact 72-byte OTA v2 domain-separated digest
        # matching firmware/core/usb/usb_proto_ota.c (vk_ota_compute_v2_digest)
        preimage = (
            b"VeriKey-OTA-v2"
            + bytes([0x01, 0x01])
            + b"esp32s3-headless".ljust(24, b"\x00")
            + hashlib.sha256(bin_data).digest()
        )
        self.assertEqual(len(preimage), 72)
        expected_domain_digest = hashlib.sha256(preimage).digest()
        raw_pk = sign_ota.Ed25519PublicKey.from_public_bytes(bytes.fromhex(pub_hex))
        raw_pk.verify(sig_bytes, expected_domain_digest)

        # Cross-preset, cross-MCU, and cross-format verification MUST fail
        for bad_args in [
            ["--mcu", "esp32s3", "--format", "esp-idf", "--preset", "esp32s3-full"],
            ["--mcu", "stm32u585", "--format", "esp-idf", "--preset", "esp32s3-headless"],
            ["--mcu", "esp32s3", "--format", "mcuboot", "--preset", "esp32s3-headless"],
        ]:
            rc_cross, _, err_cross = run_cli(
                ["verify", "--pubkey", pub_hex, *bad_args, str(bin_path), str(sig_path)]
            )
            self.assertEqual(rc_cross, 1)
            self.assertIn("INVALID Ed25519 signature", err_cross)

    def test_verify_rejects_tampered_binary_tampered_sig_and_wrong_pubkey(self) -> None:
        key_a = self.tmp_path / "a.pem"
        key_b = self.tmp_path / "b.pem"
        _, pub_a, _ = run_cli(["keygen", "--out", str(key_a)])
        _, pub_b, _ = run_cli(["keygen", "--out", str(key_b)])
        pub_a = pub_a.strip()
        pub_b = pub_b.strip()

        bin_path = self.tmp_path / "app.bin"
        bin_path.write_bytes(b"VeriKey-Firmware-Image-Payload-0001")
        sig_path = self.tmp_path / "custom.sig"
        rc_sign, _, _ = run_cli(["sign", "--key", str(key_a), "--out", str(sig_path), str(bin_path)])
        self.assertEqual(rc_sign, 0)

        # Wrong public key must fail with exit code 1
        rc_wrong_pk, _, err_wrong_pk = run_cli(
            ["verify", "--pubkey", pub_b, str(bin_path), str(sig_path)]
        )
        self.assertEqual(rc_wrong_pk, 1)
        self.assertIn("INVALID Ed25519 signature", err_wrong_pk)

        # 1-bit flip in signature must fail
        tampered_sig = bytearray(sig_path.read_bytes())
        tampered_sig[-1] ^= 0x01
        bad_sig_path = self.tmp_path / "bad.sig"
        bad_sig_path.write_bytes(bytes(tampered_sig))
        rc_bad_sig, _, err_bad_sig = run_cli(
            ["verify", "--pubkey", pub_a, str(bin_path), str(bad_sig_path)]
        )
        self.assertEqual(rc_bad_sig, 1)
        self.assertIn("INVALID Ed25519 signature", err_bad_sig)

        # 1-bit flip in binary must fail
        tampered_bin = bytearray(bin_path.read_bytes())
        tampered_bin[0] ^= 0x80
        bad_bin_path = self.tmp_path / "bad.bin"
        bad_bin_path.write_bytes(bytes(tampered_bin))
        rc_bad_bin, _, err_bad_bin = run_cli(
            ["verify", "--pubkey", pub_a, str(bad_bin_path), str(sig_path)]
        )
        self.assertEqual(rc_bad_bin, 1)
        self.assertIn("INVALID Ed25519 signature", err_bad_bin)

    def test_rejects_malformed_inputs_and_non_ed25519_keys(self) -> None:
        # Empty --key-env
        rc_empty, _, err_empty = run_cli(["pubkey", "--key-env", "UNSET_VERIKEY_ENV_VAR"])
        self.assertNotEqual(rc_empty, 0)
        self.assertIn("empty or unset", err_empty)

        # Non-Ed25519 PEM (P-256 EC key)
        ec_key = ec.generate_private_key(ec.SECP256R1())
        ec_pem = ec_key.private_bytes(
            encoding=serialization.Encoding.PEM,
            format=serialization.PrivateFormat.PKCS8,
            encryption_algorithm=serialization.NoEncryption(),
        )
        ec_path = self.tmp_path / "p256.pem"
        ec_path.write_bytes(ec_pem)
        rc_ec, _, err_ec = run_cli(["pubkey", "--key", str(ec_path)])
        self.assertNotEqual(rc_ec, 0)
        self.assertIn("not an Ed25519 private key", err_ec)

        # Invalid hex pubkey, short pubkey, and short signature
        dummy_bin = self.tmp_path / "dummy.bin"
        dummy_bin.write_bytes(b"abc")
        short_sig = self.tmp_path / "short.sig"
        short_sig.write_bytes(b"\x00" * 32)
        valid_len_sig = self.tmp_path / "len64.sig"
        valid_len_sig.write_bytes(b"\x00" * 64)

        rc_hex, _, err_hex = run_cli(["verify", "--pubkey", "zzzz", str(dummy_bin), str(valid_len_sig)])
        self.assertNotEqual(rc_hex, 0)
        self.assertIn("not valid hex", err_hex)

        rc_short_pk, _, err_short_pk = run_cli(
            ["verify", "--pubkey", "aa" * 16, str(dummy_bin), str(valid_len_sig)]
        )
        self.assertNotEqual(rc_short_pk, 0)
        self.assertIn("64 hex characters", err_short_pk)

        rc_short_sig, _, err_short_sig = run_cli(
            ["verify", "--pubkey", "aa" * 32, str(dummy_bin), str(short_sig)]
        )
        self.assertNotEqual(rc_short_sig, 0)
        self.assertIn("must be 64 bytes", err_short_sig)

        # Oversized or empty board_preset must be rejected
        rc_long_preset, _, err_long_preset = run_cli(
            ["verify", "--pubkey", "aa" * 32, "--preset", "x" * 25, str(dummy_bin), str(valid_len_sig)]
        )
        self.assertNotEqual(rc_long_preset, 0)
        self.assertIn("1..24", err_long_preset)


if __name__ == "__main__":
    unittest.main()
