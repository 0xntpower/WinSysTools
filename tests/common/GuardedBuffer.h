// GuardedBuffer.h -- bytes placed flush against a PAGE_NOACCESS page.
//
// Any read one byte past the end faults, even in a build without ASan, so a
// parser fed a GuardedBuffer cannot overread silently. ok() is false when the
// allocation failed, and data() is then nullptr.
#pragma once
#include <windows.h>
#include <cstddef>
#include <cstring>
#include <span>

namespace rews::test
{
    class GuardedBuffer
    {
    public:
        explicit GuardedBuffer(std::span<const unsigned char> bytes)
        {
            SYSTEM_INFO si{};
            ::GetSystemInfo(&si);
            const size_t page = si.dwPageSize;
            const size_t body = bytes.empty() ? page : (bytes.size() + page - 1) / page * page;
            base_ = static_cast<unsigned char*>(::VirtualAlloc(nullptr, body + page, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
            if (base_ == nullptr)
            {
                return;
            }
            DWORD old = 0;
            if (!::VirtualProtect(base_ + body, page, PAGE_NOACCESS, &old))
            {
                ::VirtualFree(base_, 0, MEM_RELEASE);
                base_ = nullptr;
                return;
            }
            unsigned char* p = base_ + body - bytes.size();
            if (!bytes.empty())
            {
                std::memcpy(p, bytes.data(), bytes.size());
            }
            data_ = p;
            size_ = bytes.size();
        }

        ~GuardedBuffer()
        {
            if (base_ != nullptr)
            {
                ::VirtualFree(base_, 0, MEM_RELEASE);
            }
        }

        GuardedBuffer(const GuardedBuffer&) = delete;
        GuardedBuffer& operator=(const GuardedBuffer&) = delete;
        GuardedBuffer(GuardedBuffer&&) = delete;
        GuardedBuffer& operator=(GuardedBuffer&&) = delete;

        [[nodiscard]] bool ok() const noexcept { return data_ != nullptr; }
        [[nodiscard]] const unsigned char* data() const noexcept { return data_; }
        [[nodiscard]] size_t size() const noexcept { return size_; }

    private:
        unsigned char* base_ = nullptr;
        const unsigned char* data_ = nullptr;
        size_t size_ = 0;
    };
}
