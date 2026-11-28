// Wipe.h -- clear secrets from memory before it is freed (S-M22, 1A-L6).
//
//   SecureWipe(s)     zero every byte of a std::string or std::wstring buffer,
//                     including the capacity past the current size, then clear it
//   WipeOnExit<S> w{s}
//                     calls SecureWipe(s) when the scope ends, on every path
//
// SecureZeroMemory is used because the compiler may drop a plain memset on a
// buffer that is about to be freed. A string that grew by push_back left freed
// copies of its shorter buffers behind, so reserve the final size before
// filling a string that will hold a secret.
#pragma once

#include <windows.h>

namespace rews
{
    template <class S>
    void SecureWipe(S& s) noexcept
    {
        // Growing to the capacity never reallocates, so this cannot throw. It
        // makes the whole buffer addressable for the wipe.
        s.resize(s.capacity());
        if (!s.empty())
        {
            ::SecureZeroMemory(s.data(), s.size() * sizeof(typename S::value_type));
        }
        s.clear();
    }

    template <class S>
    class WipeOnExit
    {
      public:
        explicit WipeOnExit(S& s) noexcept
            : s_(s)
        {
        }

        ~WipeOnExit()
        {
            SecureWipe(s_);
        }

        WipeOnExit(const WipeOnExit&) = delete;
        WipeOnExit& operator=(const WipeOnExit&) = delete;
        WipeOnExit(WipeOnExit&&) = delete;
        WipeOnExit& operator=(WipeOnExit&&) = delete;

      private:
        S& s_;
    };
}
