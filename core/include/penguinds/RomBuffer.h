/*
    PenguinDS-owned ROM memory. The deleter supports heap arrays, mapped files,
    and shared read-only ROM buffers across Host + guest multiplayer instances.
*/
#ifndef PENGUINDS_ROMBUFFER_H
#define PENGUINDS_ROMBUFFER_H

#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>

namespace penguinds
{
using RomBufferDestroyer = void (*)(std::uint8_t*, std::size_t) noexcept;

struct RomBufferDeleter
{
    RomBufferDeleter() noexcept = default;
    RomBufferDeleter(const std::default_delete<std::uint8_t[]>&) noexcept {}
    RomBufferDeleter(RomBufferDestroyer destroyer, std::size_t length) noexcept
        : destroyer_(destroyer), length_(length) {}
    explicit RomBufferDeleter(std::shared_ptr<const std::uint8_t[]> sharedOwner, std::size_t length) noexcept
        : destroyer_(nullptr), length_(length), sharedOwner_(std::move(sharedOwner)) {}

    void operator()(std::uint8_t* data) const noexcept
    {
        if (sharedOwner_)
        {
            // Shared read-only memory is released when the last shared_ptr owner drops.
            return;
        }
        if (data && destroyer_)
            destroyer_(data, length_);
    }

    bool IsShared() const noexcept { return static_cast<bool>(sharedOwner_); }
    std::size_t Length() const noexcept { return length_; }
    const std::shared_ptr<const std::uint8_t[]>& SharedOwner() const noexcept { return sharedOwner_; }

private:
    static void DeleteArray(std::uint8_t* data, std::size_t) noexcept
    {
        delete[] data;
    }

    RomBufferDestroyer destroyer_ = &DeleteArray;
    std::size_t length_ = 0;
    std::shared_ptr<const std::uint8_t[]> sharedOwner_{};
};

using RomBuffer = std::unique_ptr<std::uint8_t[], RomBufferDeleter>;

inline RomBuffer MakeRomBuffer(std::unique_ptr<std::uint8_t[]>&& data) noexcept
{
    return RomBuffer(data.release(), RomBufferDeleter{});
}

inline RomBuffer MakeSharedRomBuffer(std::shared_ptr<const std::uint8_t[]> sharedData, std::size_t length) noexcept
{
    std::uint8_t* raw = const_cast<std::uint8_t*>(sharedData.get());
    return RomBuffer(raw, RomBufferDeleter(std::move(sharedData), length));
}
}

#endif
