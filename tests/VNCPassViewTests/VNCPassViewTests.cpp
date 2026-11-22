// VNCPassViewTests -- the VNC DES core against outside answers.
//
// Lifted from the 3A proof of concept. The shipped Des.cpp is compiled
// unchanged. Every answer comes from outside the code: the FIPS DES vector,
// the key bytes of the original binary (sub_4088EF), the published VNC
// ciphertext of "Secure!", and Windows CNG DES-ECB over random keys and blocks.
// No real VNC password is read.
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <random>
#include "check.h"
#include "Oracles.h"
#include "VNCPassView/Des.h"

namespace
{
    // The bit order d3des uses for each key byte is the reverse of textbook DES.
    [[nodiscard]] uint8_t Mirror(uint8_t b)
    {
        uint8_t r = 0;
        for (int i = 0; i < 8; ++i)
        {
            r = static_cast<uint8_t>(r | (((b >> i) & 1u) << (7 - i)));
        }
        return r;
    }
}

int main()
{
    CHECK(des::selfTest());

    // FIPS 46 style vector, key 133457799BBCDFF1.
    const uint8_t fipsKey[8] = {0x13, 0x34, 0x57, 0x79, 0x9B, 0xBC, 0xDF, 0xF1};
    const uint8_t fipsPlain[8] = {0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF};
    const uint8_t fipsCipher[8] = {0x85, 0xE8, 0x13, 0x54, 0x0F, 0x0A, 0xB4, 0x05};
    uint8_t got[8] = {};
    des::encryptBlock(fipsKey, fipsPlain, got);
    CHECK(std::memcmp(got, fipsCipher, 8) == 0);
    des::decryptBlock(fipsKey, fipsCipher, got);
    CHECK(std::memcmp(got, fipsPlain, 8) == 0);

    // The original writes 17 52 6B 06 23 4E 58 07 in sub_4088EF and d3des reads it low bit first.
    const uint8_t d3desKey[8] = {0x17, 0x52, 0x6B, 0x06, 0x23, 0x4E, 0x58, 0x07};
    for (int i = 0; i < 8; ++i)
    {
        CHECK(des::kVncKey[static_cast<size_t>(i)] == Mirror(d3desKey[i]));
    }

    // Published VNC ciphertext of "Secure!".
    const uint8_t secure[8] = {0xD7, 0xA5, 0x14, 0xD8, 0xC5, 0x56, 0xAA, 0xDE};
    CHECK(des::vncDecrypt(secure, 8) == "Secure!");

    // Under one whole block there is nothing to decrypt.
    CHECK(des::vncDecrypt(secure, 0).empty());
    CHECK(des::vncDecrypt(secure, 7).empty());

    // Differential against CNG over random keys and blocks, both directions.
    std::mt19937_64 rng(12345);
    int agree = 0;
    bool cngOk = true;
    constexpr int kRounds = 2000;
    for (int n = 0; n < kRounds && cngOk; ++n)
    {
        uint8_t key[8] = {};
        uint8_t in[8] = {};
        uint8_t mine[8] = {};
        uint8_t os[8] = {};
        for (auto& x : key)
        {
            x = static_cast<uint8_t>(rng());
        }
        for (auto& x : in)
        {
            x = static_cast<uint8_t>(rng());
        }
        des::encryptBlock(key, in, mine);
        cngOk = rews::oracle::DesEcb(key, in, os, false);
        agree += std::memcmp(mine, os, 8) == 0 ? 1 : 0;
        des::decryptBlock(key, in, mine);
        cngOk = cngOk && rews::oracle::DesEcb(key, in, os, true);
        agree += std::memcmp(mine, os, 8) == 0 ? 1 : 0;
    }
    CHECK(cngOk);
    CHECK(agree == 2 * kRounds);

    return rews::test::Report("VNCPassViewTests");
}
