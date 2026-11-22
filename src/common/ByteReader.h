// ByteReader.h -- bounds-checked reads over an untrusted byte buffer (B-H2).
//
// Parsers of data the tool does not control (PE resources, event-log records,
// remote replies, credential blobs, packets) read through this instead of
// adding offsets to a raw pointer. The length travels with the data, so a read
// that would run past the end returns std::nullopt instead of touching memory
// outside the buffer. Reads go through memcpy, so unaligned fields are fine and
// compile to a plain load.
//
//   At<T>(off)        a trivially copyable T at off, or nullopt if it does not fit
//   Slice(off, n)     the n bytes at off, or nullopt if they do not fit
//   From(off)         everything from off to the end, or nullopt if off is past it
//   Size()            the buffer length
//
// Offsets and counts read from the data itself are checked against the
// buffer, never against each other, so a hostile count cannot wrap the check.
// Wrap a nested record with ByteReader{*reader.Slice(off, len)} and check every
// field against that record, not against the outer page.
#pragma once

#include <cstddef>
#include <cstring>
#include <optional>
#include <span>
#include <type_traits>

namespace rews
{
    class ByteReader
    {
      public:
        constexpr ByteReader() noexcept = default;

        explicit constexpr ByteReader(std::span<const std::byte> data) noexcept
            : data_(data)
        {
        }

        // A null pointer is accepted only with a zero length.
        ByteReader(const void* data, std::size_t size) noexcept
            : data_(data != nullptr ? std::span<const std::byte>(static_cast<const std::byte*>(data), size)
                                    : std::span<const std::byte>())
        {
        }

        template <class T>
        [[nodiscard]] std::optional<T> At(std::size_t offset) const noexcept
        {
            static_assert(std::is_trivially_copyable_v<T>, "ByteReader::At reads trivially copyable types only");
            if (offset > data_.size() || data_.size() - offset < sizeof(T))
            {
                return std::nullopt;
            }
            T value{};
            std::memcpy(&value, data_.subspan(offset, sizeof(T)).data(), sizeof(T));
            return value;
        }

        [[nodiscard]] std::optional<std::span<const std::byte>> Slice(std::size_t offset,
                                                                      std::size_t count) const noexcept
        {
            if (offset > data_.size() || data_.size() - offset < count)
            {
                return std::nullopt;
            }
            return data_.subspan(offset, count);
        }

        [[nodiscard]] std::optional<std::span<const std::byte>> From(std::size_t offset) const noexcept
        {
            if (offset > data_.size())
            {
                return std::nullopt;
            }
            return data_.subspan(offset);
        }

        [[nodiscard]] constexpr std::size_t Size() const noexcept
        {
            return data_.size();
        }

        [[nodiscard]] constexpr std::span<const std::byte> Bytes() const noexcept
        {
            return data_;
        }

      private:
        std::span<const std::byte> data_;
    };
}
