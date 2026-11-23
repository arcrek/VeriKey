set(CANOKEY_CRYPTO_DIR "${CMAKE_CURRENT_LIST_DIR}/../../external/canokey-core/canokey-crypto")

set(CANOKEY_CRYPTO_SRCS
    "${CANOKEY_CRYPTO_DIR}/src/aes.c"
    "${CANOKEY_CRYPTO_DIR}/src/algo.c"
    "${CANOKEY_CRYPTO_DIR}/src/block-cipher.c"
    "${CANOKEY_CRYPTO_DIR}/src/crc.c"
    "${CANOKEY_CRYPTO_DIR}/src/crypto-util.c"
    "${CANOKEY_CRYPTO_DIR}/src/des.c"
    "${CANOKEY_CRYPTO_DIR}/src/ecc.c"
    "${CANOKEY_CRYPTO_DIR}/src/hmac.c"
    "${CANOKEY_CRYPTO_DIR}/src/keccak_p1600.c"
    "${CANOKEY_CRYPTO_DIR}/src/memzero.c"
    "${CANOKEY_CRYPTO_DIR}/src/ml-dsa-65.c"
    "${CANOKEY_CRYPTO_DIR}/src/ml-kem-768.c"
    "${CANOKEY_CRYPTO_DIR}/src/rand.c"
    "${CANOKEY_CRYPTO_DIR}/src/rsa.c"
    "${CANOKEY_CRYPTO_DIR}/src/sha.c"
    "${CANOKEY_CRYPTO_DIR}/src/sha3.c"
    "${CANOKEY_CRYPTO_DIR}/src/sm2_ke.c"
    "${CANOKEY_CRYPTO_DIR}/src/sm3.c"
)

idf_component_register(
    SRCS
        "verikey_crypto_psa.c"
        "ed25519_standalone.c"
        ${CANOKEY_CRYPTO_SRCS}
    INCLUDE_DIRS
        "include"
        "${CANOKEY_CRYPTO_DIR}/include"
    REQUIRES
        mbedtls
        nvs_flash
        esp_hw_support
        esp_system
        bootloader_support
)

# Enable PSA Crypto (TF-PSA-Crypto / mbedTLS 4.1.1) in canokey-crypto sha.c & aes.c
target_compile_definitions(${COMPONENT_LIB} PUBLIC USE_MBEDCRYPTO)

# Keep strict warnings on VeriKey code; relax upstream canokey-crypto warnings under GCC 15 / gnu23
set_source_files_properties(${CANOKEY_CRYPTO_SRCS} PROPERTIES
    COMPILE_OPTIONS "-Wno-error;-Wno-implicit-fallthrough;-Wno-unused-function;-Wno-unused-variable"
)
# ESP-IDF's TF-PSA-Crypto lacks MBEDTLS_ECP_DP_ED25519; weak K__ed25519_* in ecc.c are
# overridden by ed25519_standalone.c, so alias the enum for ecc.c compilation only.
set_source_files_properties("${CANOKEY_CRYPTO_DIR}/src/ecc.c" PROPERTIES
    COMPILE_DEFINITIONS "MBEDTLS_ECP_DP_ED25519=MBEDTLS_ECP_DP_NONE"
)
# Post-quantum ML-DSA/ML-KEM submodules are not used in Phase 1
set_source_files_properties(
    "${CANOKEY_CRYPTO_DIR}/src/ml-dsa-65.c"
    "${CANOKEY_CRYPTO_DIR}/src/ml-kem-768.c"
    PROPERTIES COMPILE_OPTIONS "-UUSE_MBEDCRYPTO;-Wno-error"
)
