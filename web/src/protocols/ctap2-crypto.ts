export type PinProtocolVersion = 1 | 2;

export interface SharedSecret {
  protocol: PinProtocolVersion;
  aesKey: Uint8Array;
  hmacKey: Uint8Array;
}

const ZERO_IV = new Uint8Array(16);
const ZERO_SALT_32 = new Uint8Array(32);

function toBufferSource(bytes: Uint8Array): ArrayBuffer {
  const copy = new Uint8Array(bytes.byteLength);
  copy.set(bytes);
  return copy.buffer;
}

export function zeroize(...buffers: Array<Uint8Array | null | undefined>): void {
  for (const buf of buffers) {
    if (buf) {
      buf.fill(0);
    }
  }
}

export function zeroizeSharedSecret(secret: SharedSecret | null | undefined): void {
  if (!secret) return;
  zeroize(secret.aesKey, secret.hmacKey);
}

/** Pure Web Crypto unpadded AES-256-CBC encrypt (plaintext must be a non-empty multiple of 16 bytes). */
export async function aes256CbcEncryptUnpadded(
  keyBytes: Uint8Array,
  iv: Uint8Array,
  plaintext: Uint8Array,
): Promise<Uint8Array> {
  if (keyBytes.length !== 32) {
    throw new Error('AES-256 key must be 32 bytes');
  }
  if (iv.length !== 16) {
    throw new Error('AES-CBC IV must be 16 bytes');
  }
  if (plaintext.length === 0 || plaintext.length % 16 !== 0) {
    throw new Error('Unpadded AES-CBC plaintext length must be a positive multiple of 16');
  }
  const key = await crypto.subtle.importKey(
    'raw',
    toBufferSource(keyBytes),
    { name: 'AES-CBC' },
    false,
    ['encrypt'],
  );
  const padded = new Uint8Array(
    await crypto.subtle.encrypt(
      { name: 'AES-CBC', iv: toBufferSource(iv) },
      key,
      toBufferSource(plaintext),
    ),
  );
  // Web Crypto appends a full 16-byte PKCS#7 padding block; trim it for unpadded CTAP2 CBC.
  return padded.slice(0, plaintext.length);
}

/** Pure Web Crypto unpadded AES-256-CBC decrypt (ciphertext must be a non-empty multiple of 16 bytes). */
export async function aes256CbcDecryptUnpadded(
  keyBytes: Uint8Array,
  iv: Uint8Array,
  ciphertext: Uint8Array,
): Promise<Uint8Array> {
  if (keyBytes.length !== 32) {
    throw new Error('AES-256 key must be 32 bytes');
  }
  if (iv.length !== 16) {
    throw new Error('AES-CBC IV must be 16 bytes');
  }
  if (ciphertext.length === 0 || ciphertext.length % 16 !== 0) {
    throw new Error('Unpadded AES-CBC ciphertext length must be a positive multiple of 16');
  }
  const key = await crypto.subtle.importKey(
    'raw',
    toBufferSource(keyBytes),
    { name: 'AES-CBC' },
    false,
    ['encrypt', 'decrypt'],
  );
  // Synthesize a valid trailing PKCS#7 block (16 x 0x10) chained from the last ciphertext block.
  const lastBlock = ciphertext.slice(ciphertext.length - 16);
  const syntheticPadBlock = new Uint8Array(
    await crypto.subtle.encrypt(
      { name: 'AES-CBC', iv: toBufferSource(lastBlock) },
      key,
      new ArrayBuffer(0),
    ),
  );
  const augmented = new Uint8Array(ciphertext.length + 16);
  augmented.set(ciphertext, 0);
  augmented.set(syntheticPadBlock.slice(0, 16), ciphertext.length);
  const decrypted = new Uint8Array(
    await crypto.subtle.decrypt(
      { name: 'AES-CBC', iv: toBufferSource(iv) },
      key,
      toBufferSource(augmented),
    ),
  );
  zeroize(augmented, syntheticPadBlock);
  return decrypted;
}

export async function sha256(data: Uint8Array): Promise<Uint8Array> {
  return new Uint8Array(await crypto.subtle.digest('SHA-256', toBufferSource(data)));
}

export async function hmacSha256(keyBytes: Uint8Array, message: Uint8Array): Promise<Uint8Array> {
  const key = await crypto.subtle.importKey(
    'raw',
    toBufferSource(keyBytes),
    { name: 'HMAC', hash: 'SHA-256' },
    false,
    ['sign'],
  );
  return new Uint8Array(await crypto.subtle.sign('HMAC', key, toBufferSource(message)));
}

async function hkdfSha256(
  ikm: Uint8Array,
  salt: Uint8Array,
  infoText: string,
  lengthBytes: number,
): Promise<Uint8Array> {
  const baseKey = await crypto.subtle.importKey(
    'raw',
    toBufferSource(ikm),
    'HKDF',
    false,
    ['deriveBits'],
  );
  const info = new TextEncoder().encode(infoText);
  const bits = await crypto.subtle.deriveBits(
    {
      name: 'HKDF',
      hash: 'SHA-256',
      salt: toBufferSource(salt),
      info: toBufferSource(info),
    },
    baseKey,
    lengthBytes * 8,
  );
  return new Uint8Array(bits);
}

export async function deriveSharedSecretFromZ(
  z: Uint8Array,
  protocol: PinProtocolVersion,
): Promise<SharedSecret> {
  if (protocol === 1) {
    const key = await sha256(z);
    return {
      protocol: 1,
      aesKey: key,
      hmacKey: key.slice(),
    };
  }
  const hmacKey = await hkdfSha256(z, ZERO_SALT_32, 'CTAP2 HMAC key', 32);
  const aesKey = await hkdfSha256(z, ZERO_SALT_32, 'CTAP2 AES key', 32);
  return { protocol: 2, hmacKey, aesKey };
}

export async function generateEphemeralP256(): Promise<{
  keyPair: CryptoKeyPair;
  cosePublicKey: Map<number, unknown>;
}> {
  const keyPair = await crypto.subtle.generateKey(
    { name: 'ECDH', namedCurve: 'P-256' },
    true,
    ['deriveBits'],
  );
  const raw = new Uint8Array(await crypto.subtle.exportKey('raw', keyPair.publicKey));
  const x = raw.slice(1, 33);
  const y = raw.slice(33, 65);
  const cosePublicKey = new Map<number, unknown>([
    [1, 2], // kty: EC2
    [3, -25], // alg: ECDH-ES+HKDF-256
    [-1, 1], // crv: P-256
    [-2, x],
    [-3, y],
  ]);
  return { keyPair, cosePublicKey };
}

export async function deriveSharedSecret(
  platformPrivateKey: CryptoKey,
  peerCoseKey: Map<number, unknown>,
  protocol: PinProtocolVersion,
): Promise<SharedSecret> {
  const x = peerCoseKey.get(-2) as Uint8Array;
  const y = peerCoseKey.get(-3) as Uint8Array;
  if (!(x instanceof Uint8Array) || !(y instanceof Uint8Array) || x.length !== 32 || y.length !== 32) {
    throw new Error('Invalid peer COSE P-256 public key');
  }
  const rawPeer = new Uint8Array(65);
  rawPeer[0] = 0x04;
  rawPeer.set(x, 1);
  rawPeer.set(y, 33);

  const peerKey = await crypto.subtle.importKey(
    'raw',
    toBufferSource(rawPeer),
    { name: 'ECDH', namedCurve: 'P-256' },
    false,
    [],
  );
  const z = new Uint8Array(
    await crypto.subtle.deriveBits(
      { name: 'ECDH', public: peerKey },
      platformPrivateKey,
      256,
    ),
  );
  try {
    return await deriveSharedSecretFromZ(z, protocol);
  } finally {
    zeroize(z);
  }
}

export async function pinProtocolEncrypt(
  secret: SharedSecret,
  plaintext: Uint8Array,
  explicitIv?: Uint8Array,
): Promise<Uint8Array> {
  if (secret.protocol === 1) {
    return aes256CbcEncryptUnpadded(secret.aesKey, ZERO_IV, plaintext);
  }
  const iv = explicitIv ? explicitIv.slice(0, 16) : crypto.getRandomValues(new Uint8Array(16));
  const ct = await aes256CbcEncryptUnpadded(secret.aesKey, iv, plaintext);
  const out = new Uint8Array(16 + ct.length);
  out.set(iv, 0);
  out.set(ct, 16);
  return out;
}

export async function pinProtocolDecrypt(
  secret: SharedSecret,
  ciphertext: Uint8Array,
): Promise<Uint8Array> {
  if (secret.protocol === 1) {
    return aes256CbcDecryptUnpadded(secret.aesKey, ZERO_IV, ciphertext);
  }
  if (ciphertext.length < 32 || ciphertext.length % 16 !== 0) {
    throw new Error('Invalid PIN protocol v2 ciphertext length');
  }
  const iv = ciphertext.slice(0, 16);
  const ct = ciphertext.slice(16);
  return aes256CbcDecryptUnpadded(secret.aesKey, iv, ct);
}

export async function pinProtocolAuthenticate(
  keyBytes: Uint8Array,
  message: Uint8Array,
  protocol: PinProtocolVersion,
): Promise<Uint8Array> {
  const mac = await hmacSha256(keyBytes, message);
  return protocol === 1 ? mac.slice(0, 16) : mac;
}

/** Pad a UTF-8 PIN to 64 bytes with trailing 0x00 per CTAP2 ClientPIN spec. */
export function padPin64(pinBytes: Uint8Array): Uint8Array {
  if (pinBytes.length < 4 || pinBytes.length > 63) {
    throw new Error('PIN must be between 4 and 63 UTF-8 bytes');
  }
  const padded = new Uint8Array(64);
  padded.set(pinBytes, 0);
  return padded;
}
