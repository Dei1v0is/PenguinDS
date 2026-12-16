/*
    PenguinDS-owned ROM memory. The deleter supports heap arrays and mapped files.
*/
#ifndef PENGUINDS_ROMBUFFER_H
#define PENGUINDS_ROMBUFFER_H

#include <cstddef>
#include <cstdint>
#include <memory>

namespace penguinds
{
using RomBufferDestroyer = void (*)(std::uint8_t*, std::size_t) noexcept;

struct RomBufferDeleter
{
    RomBufferDeleter() noexcept = default;
    RomBufferDeleter(const std::default_delete<std::uint8_t[]>&) noexcept {}
    RomBufferDeleter(RomBufferDestroyer destroyer, std::size_t length) noexcept
        : destroyer_(destroyer), length_(length) {}

    void operator()(std::uint8_t* data) const noexcept
    {
        if (data)
            destroyer_(data, length_);
    }

private:
    static void DeleteArray(std::uint8_t* data, std::size_t) noexcept
    {
        delete[] data;
    }

    RomBufferDestroyer destroyer_ = &DeleteArray;
    std::size_t length_ = 0;
};

using RomBuffer = std::unique_ptr<std::uint8_t[], RomBufferDeleter>;

inline RomBuffer MakeRomBuffer(std::unique_ptr<std::uint8_t[]>&& data) noexcept
{
    return RomBuffer(data.release(), RomBufferDeleter{});
}
}

#endif
