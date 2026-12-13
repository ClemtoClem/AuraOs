#include "dev/drivers/console.hpp"

#include "kernel/console.hpp"

namespace aura::kernel::dev {

namespace {

    /// Octets transmis à la console par appel. `Console::Print` attend une
    /// chaîne terminée par un zéro, que le flux ne porte pas : on la
    /// reconstitue par morceaux sur la pile.
    constexpr std::size_t CHUNK = 128;

} /* namespace */

DeviceResult<lib::Box<ConsoleStream>> ConsoleStream::Create(Device& device) {
    auto stream = lib::Box<ConsoleStream>::TryMake();
    if (stream.IsNone()) {
        return lib::Err(DeviceError::NoMemory);
    }

    auto node = fs::DeviceFileSystem().Publish(device.Name(), *stream.Value());
    if (node.IsError()) {
        return lib::Err(fs::ToDeviceError(node.Error()));
    }
    stream.Value()->m_node = std::move(node.Value());
    return lib::Ok(std::move(stream.Value()));
}

DeviceResult<std::size_t> ConsoleStream::Read(lib::Span<std::uint8_t> /*destination*/) {
    return lib::Ok(std::size_t{0});
}

DeviceResult<std::size_t> ConsoleStream::Write(lib::Span<const std::uint8_t> source) {
    char chunk[CHUNK + 1];

    std::size_t written = 0;
    while (written < source.Size()) {
        const std::size_t remaining = source.Size() - written;
        const std::size_t length    = (remaining < CHUNK) ? remaining : CHUNK;

        std::size_t kept = 0;
        for (std::size_t index = 0; index < length; ++index) {
            const auto byte = source[written + index];
            // Un zéro dans le flux couperait la chaîne à cet endroit, et la
            // suite du morceau serait perdue sans que personne ne le sache.
            if (byte != 0) {
                chunk[kept++] = static_cast<char>(byte);
            }
        }
        chunk[kept] = '\0';

        Console::Print(chunk);
        written += length;
    }
    return lib::Ok(written);
}

} // namespace aura::kernel::dev
