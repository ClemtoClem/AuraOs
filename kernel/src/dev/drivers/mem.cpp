#include "dev/drivers/mem.hpp"

#include "kernel/memory.hpp"

namespace aura::kernel::dev {

DeviceResult<lib::Box<MemStream>> MemStream::Create(Device& device) {
    Kind kind = Kind::Null;
    if (device.IsCompatible("aura,zero")) {
        kind = Kind::Zero;
    } else if (device.IsCompatible("aura,full")) {
        kind = Kind::Full;
    } else if (!device.IsCompatible("aura,null")) {
        return lib::Err(DeviceError::NotSupported);
    }

    auto stream = lib::Box<MemStream>::TryMake(kind);
    if (stream.IsNone()) {
        return lib::Err(DeviceError::NoMemory);
    }

    // Publié une fois l'objet à son adresse définitive : le nœud la retient.
    auto node = fs::DeviceFileSystem().Publish(device.Name(), *stream.Value());
    if (node.IsError()) {
        return lib::Err(fs::ToDeviceError(node.Error()));
    }
    stream.Value()->m_node = std::move(node.Value());
    return lib::Ok(std::move(stream.Value()));
}

DeviceResult<std::size_t> MemStream::Read(lib::Span<std::uint8_t> destination) {
    if (m_kind == Kind::Null) {
        return lib::Ok(std::size_t{0});
    }
    if (!destination.IsEmpty()) {
        memset(destination.Data(), 0, destination.Size());
    }
    return lib::Ok(destination.Size());
}

DeviceResult<std::size_t> MemStream::Write(lib::Span<const std::uint8_t> source) {
    if (m_kind == Kind::Full) {
        return lib::Err(DeviceError::NoSpace);
    }
    return lib::Ok(source.Size());
}

} // namespace aura::kernel::dev
