#include "FastHash.h"
#include <juce_cryptography/juce_cryptography.h>

#ifdef _WIN32
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <windows.h>
 #include <bcrypt.h>
 #pragma comment (lib, "bcrypt.lib")
#endif

juce::String FastHash::sha256Hex (const void* data, size_t size)
{
   #ifdef _WIN32
    // BCryptHash は Windows 10 から。1 回で計算する (ULONG に収まる大きさだけ。セッションは 64 MB まで)
    if (size <= 0xffffffffu)
    {
        unsigned char digest[32] {};
        const auto status = BCryptHash (BCRYPT_SHA256_ALG_HANDLE, nullptr, 0,
                                        static_cast<PUCHAR> (const_cast<void*> (data)), (ULONG) size,
                                        digest, (ULONG) sizeof (digest));
        if (BCRYPT_SUCCESS (status))
            return juce::String::toHexString (digest, (int) sizeof (digest), 0);
    }
   #endif

    return juce::SHA256 (data, size).toHexString();
}
