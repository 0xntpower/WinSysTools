// Clipboard.h -- put Unicode text on the clipboard (1A-L4, S-L34).
//
// Replaces the 19 CopyToClipboard copies, which wrote through an unchecked
// GlobalLock and leaked the HGLOBAL when SetClipboardData failed. Here every
// step is checked and the memory is freed unless the clipboard took it.
//
// Privacy::Normal behaves as the copies do. Privacy::Secret also marks the data
// so Windows keeps it out of clipboard history (Win+V) and out of cloud
// clipboard sync, and asks clipboard monitors to skip it. Use it in the tools
// that copy passwords, keys or credentials (CredentialsFileView, VNCPassView,
// rdpv, SniffPass, ProductKeyScanner). The three marker formats are documented
// at learn.microsoft.com under "Clipboard Formats", cloud clipboard section.
//
// An empty string is copied as an empty string, as the copies did. A caller that
// should not touch the clipboard for an empty selection checks that first.
#pragma once

#include <windows.h>

#include <cstring>
#include <string_view>

namespace rews
{
    enum class Privacy
    {
        Normal,
        Secret
    };

    namespace detail
    {
        // Hand a moveable block holding bytes to the open clipboard. Returns false
        // and frees the block when the clipboard does not take it.
        [[nodiscard]] inline bool SetClipboardBytes(UINT format, const void* data, size_t bytes)
        {
            HGLOBAL h = ::GlobalAlloc(GMEM_MOVEABLE, bytes);
            if (h == nullptr)
            {
                return false;
            }
            void* const dst = ::GlobalLock(h);
            if (dst == nullptr)
            {
                ::GlobalFree(h);
                return false;
            }
            std::memcpy(dst, data, bytes);
            ::GlobalUnlock(h);
            if (::SetClipboardData(format, h) == nullptr)
            {
                ::GlobalFree(h);
                return false;
            }
            return true; // the clipboard owns h now
        }

        [[nodiscard]] inline bool MarkSecret()
        {
            const DWORD zero = 0;
            const UINT exclude = ::RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing");
            const UINT history = ::RegisterClipboardFormatW(L"CanIncludeInClipboardHistory");
            const UINT cloud = ::RegisterClipboardFormatW(L"CanUploadToCloudClipboard");
            if (exclude == 0 || history == 0 || cloud == 0)
            {
                return false;
            }
            return SetClipboardBytes(exclude, &zero, sizeof(zero)) && SetClipboardBytes(history, &zero, sizeof(zero)) &&
                   SetClipboardBytes(cloud, &zero, sizeof(zero));
        }
    }

    // Replace the clipboard contents with text as CF_UNICODETEXT. Returns false
    // when the clipboard could not be opened or did not take the data. With
    // Privacy::Secret the text is not left on the clipboard unless the privacy
    // markers were set too.
    [[nodiscard]] inline bool CopyTextToClipboard(HWND owner, std::wstring_view text, Privacy privacy = Privacy::Normal)
    {
        if (!::OpenClipboard(owner))
        {
            return false;
        }
        bool ok = ::EmptyClipboard() != FALSE;
        if (ok && privacy == Privacy::Secret)
        {
            ok = detail::MarkSecret();
        }
        if (ok)
        {
            // Copy the characters and append the terminator the format needs.
            const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
            HGLOBAL h = ::GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, bytes);
            ok = h != nullptr;
            if (ok)
            {
                void* const dst = ::GlobalLock(h);
                ok = dst != nullptr;
                if (ok)
                {
                    std::memcpy(dst, text.data(), text.size() * sizeof(wchar_t));
                    ::GlobalUnlock(h);
                    ok = ::SetClipboardData(CF_UNICODETEXT, h) != nullptr;
                }
                if (!ok)
                {
                    ::GlobalFree(h);
                }
            }
        }
        if (!ok && privacy == Privacy::Secret)
        {
            ::EmptyClipboard(); // never leave half of a secret copy behind
        }
        ::CloseClipboard();
        return ok;
    }
}
