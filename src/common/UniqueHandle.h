// UniqueHandle.h -- move-only owners for Win32 handles (B-L3).
//
// One small template, UniqueResource<Traits>, owns a handle and closes it once.
// A Traits type names the handle type, its empty value and its close call:
//
//   UniqueHandle   HANDLE, empty is nullptr                (OpenProcess, CreateEvent,
//                                                           CreateThread, OpenThread)
//   UniqueFile     HANDLE, empty is INVALID_HANDLE_VALUE   (CreateFile, CreateNamedPipe,
//                                                           CreateToolhelp32Snapshot)
//   UniqueHKey     HKEY, closed with RegCloseKey
//   UniqueModule   HMODULE, released with FreeLibrary
//   UniqueLocal    HLOCAL, released with LocalFree         (FormatMessage buffers,
//                                                           ConvertSidToStringSid)
//
// std::unique_ptr cannot hold INVALID_HANDLE_VALUE as its empty state without a
// fancy pointer type, so this is a dedicated class rather than a deleter. ATL's
// CHandle treats only nullptr as empty, which is why CreateFile results need
// UniqueFile.
//
// Use: construct from the API result, test with operator bool, read with get().
// For an API that returns the handle through an out parameter, pass put(), which
// closes any handle already held and hands back the slot to fill.
#pragma once

#include <windows.h>

#include <utility>

namespace rews
{
    template <class Traits>
    class UniqueResource
    {
      public:
        using Handle = typename Traits::Handle;

        UniqueResource() noexcept = default;

        explicit UniqueResource(Handle h) noexcept
            : h_(h)
        {
        }

        ~UniqueResource()
        {
            reset();
        }

        UniqueResource(const UniqueResource&) = delete;
        UniqueResource& operator=(const UniqueResource&) = delete;

        UniqueResource(UniqueResource&& other) noexcept
            : h_(other.release())
        {
        }

        UniqueResource& operator=(UniqueResource&& other) noexcept
        {
            if (this != &other)
            {
                reset(other.release());
            }
            return *this;
        }

        [[nodiscard]] Handle get() const noexcept
        {
            return h_;
        }

        [[nodiscard]] bool valid() const noexcept
        {
            return h_ != Traits::Empty();
        }

        explicit operator bool() const noexcept
        {
            return valid();
        }

        // Close the current handle, if any, and take ownership of h.
        void reset(Handle h = Traits::Empty()) noexcept
        {
            if (h_ != Traits::Empty())
            {
                Traits::Close(h_);
            }
            h_ = h;
        }

        // Give up ownership without closing.
        [[nodiscard]] Handle release() noexcept
        {
            return std::exchange(h_, Traits::Empty());
        }

        // Close the current handle and return the slot for an API that writes a
        // handle through an out parameter.
        [[nodiscard]] Handle* put() noexcept
        {
            reset();
            return &h_;
        }

      private:
        Handle h_ = Traits::Empty();
    };

    struct KernelHandleTraits
    {
        using Handle = HANDLE;
        [[nodiscard]] static Handle Empty() noexcept
        {
            return nullptr;
        }
        static void Close(Handle h) noexcept
        {
            ::CloseHandle(h);
        }
    };

    struct FileHandleTraits
    {
        using Handle = HANDLE;
        [[nodiscard]] static Handle Empty() noexcept
        {
            return INVALID_HANDLE_VALUE;
        }
        static void Close(Handle h) noexcept
        {
            ::CloseHandle(h);
        }
    };

    struct RegKeyTraits
    {
        using Handle = HKEY;
        [[nodiscard]] static Handle Empty() noexcept
        {
            return nullptr;
        }
        static void Close(Handle h) noexcept
        {
            ::RegCloseKey(h);
        }
    };

    struct ModuleTraits
    {
        using Handle = HMODULE;
        [[nodiscard]] static Handle Empty() noexcept
        {
            return nullptr;
        }
        static void Close(Handle h) noexcept
        {
            ::FreeLibrary(h);
        }
    };

    struct LocalTraits
    {
        using Handle = HLOCAL;
        [[nodiscard]] static Handle Empty() noexcept
        {
            return nullptr;
        }
        static void Close(Handle h) noexcept
        {
            ::LocalFree(h);
        }
    };

    using UniqueHandle = UniqueResource<KernelHandleTraits>;
    using UniqueFile = UniqueResource<FileHandleTraits>;
    using UniqueHKey = UniqueResource<RegKeyTraits>;
    using UniqueModule = UniqueResource<ModuleTraits>;
    using UniqueLocal = UniqueResource<LocalTraits>;
}
