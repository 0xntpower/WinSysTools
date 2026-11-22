// ComInit.h -- balanced COM initialisation for one thread (B-L2).
//
// CoUninitialize must be called once for every CoInitializeEx that succeeded,
// S_FALSE included, and never after one that failed. Most tools call it
// unconditionally, which is unbalanced when CoInitializeEx returned
// RPC_E_CHANGED_MODE. This guard records the result and uninitialises only
// after a success.
//
// Construct it first on the thread, with the apartment the original uses
// (lead decision: the original's CoInitializeEx flag when IDA shows it,
// otherwise COINIT_APARTMENTTHREADED for any thread that shows shell dialogs),
// and check Result() or ok() before using COM.
#pragma once

#include <windows.h>
#include <objbase.h>

namespace rews
{
    class ComInit
    {
      public:
        explicit ComInit(DWORD model) noexcept
            : hr_(::CoInitializeEx(nullptr, model))
        {
        }

        ~ComInit()
        {
            if (SUCCEEDED(hr_))
            {
                ::CoUninitialize();
            }
        }

        ComInit(const ComInit&) = delete;
        ComInit& operator=(const ComInit&) = delete;
        ComInit(ComInit&&) = delete;
        ComInit& operator=(ComInit&&) = delete;

        [[nodiscard]] HRESULT Result() const noexcept
        {
            return hr_;
        }

        [[nodiscard]] bool ok() const noexcept
        {
            return SUCCEEDED(hr_);
        }

      private:
        HRESULT hr_;
    };
}
