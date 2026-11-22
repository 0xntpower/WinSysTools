// Des.h -- the VNC password obfuscation core.
//
// VNC stores a password by DES-encrypting it (ECB) with a fixed, well-known 8-byte
// key. VNCPassView recovers the plaintext by DES-decrypting each 8-byte block with
// that same key. The original binary ships a d3des (Richard Outerbridge) decryptor
// whose key schedule is pre-set for decryption and whose key bytes are written one
// at a time in sub_4088EF -- exactly the constant below.
//
// This is a clean, standard DES rather than a transliteration of the d3des tables.
// VNC's d3des reads each key byte least significant bit first (its bytebit table is
// reversed), so in textbook-DES terms the key is the sub_4088EF constant with every
// byte bit-mirrored. selfTest() proves the core against the FIPS DES test vector and
// proves the VNC decrypt against a published VNC ciphertext.
#pragma once
#include <cstdint>
#include <array>
#include <string>

namespace des
{
    // The fixed VNC DES key. sub_4088EF writes 17 52 6B 06 23 4E 58 07, which d3des
    // consumes low bit first. This is the same key in textbook-DES bit order.
    inline constexpr std::array<uint8_t, 8> kVncKey = {
        0xE8, 0x4A, 0xD6, 0x60, 0xC4, 0x72, 0x1A, 0xE0
    };

    void encryptBlock(const uint8_t key[8], const uint8_t in[8], uint8_t out[8]);
    void decryptBlock(const uint8_t key[8], const uint8_t in[8], uint8_t out[8]);

    // Decrypt a stored VNC blob: every whole 8-byte block is DES-decrypted with
    // kVncKey. The plaintext is an ASCII password (VNC caps it at 8 characters),
    // so the result is cut at the first NUL.
    [[nodiscard]] std::string vncDecrypt(const uint8_t* cipher, size_t len);

    [[nodiscard]] bool selfTest();
}
