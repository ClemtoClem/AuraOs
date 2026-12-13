#include "dev/block_device.hpp"

namespace aura::kernel::dev {

DeviceResult<std::uint64_t> BlockDevice::Validate(std::uint64_t first, std::size_t bytes) const {
    const std::uint32_t block_size = BlockSize();
    if (block_size == 0) {
        // Un pilote qui annonce des blocs vides diviserait par zéro plus bas.
        return lib::Err(DeviceError::HardwareError);
    }
    if (bytes == 0 || bytes % block_size != 0) {
        return lib::Err(DeviceError::Unaligned);
    }

    const std::uint64_t count = bytes / block_size;
    const std::uint64_t total = BlockCount();

    // Deux comparaisons plutôt qu'une somme : `first + count` peut déborder et
    // passer pour un transfert légitime au début du support.
    if (first >= total || count > total - first) {
        return lib::Err(DeviceError::OutOfRange);
    }
    return lib::Ok(count);
}

DeviceStatus BlockDevice::ReadBlocks(std::uint64_t first, lib::Span<std::uint8_t> destination) {
    const auto count = Validate(first, destination.Size());
    if (count.IsError()) {
        return lib::Err(count.Error());
    }
    return DoRead(first, count.Value(), destination);
}

DeviceStatus BlockDevice::WriteBlocks(std::uint64_t first, lib::Span<const std::uint8_t> source) {
    if (IsReadOnly()) {
        return lib::Err(DeviceError::ReadOnly);
    }
    const auto count = Validate(first, source.Size());
    if (count.IsError()) {
        return lib::Err(count.Error());
    }
    return DoWrite(first, count.Value(), source);
}

} // namespace aura::kernel::dev
