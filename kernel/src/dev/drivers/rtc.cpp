#include "dev/drivers/rtc.hpp"

#include "hal/rtc.hpp"
#include "kernel/memory.hpp"
#include "lib/text.hpp"

namespace aura::kernel::dev {

namespace {

    /// Entier sur `width` chiffres, complété à gauche par des zéros.
    template <std::size_t N>
    void AppendPadded(lib::BasicString<N>& text, unsigned value, unsigned width) {
        unsigned divisor = 1;
        for (unsigned digit = 1; digit < width; ++digit) {
            divisor *= 10;
        }
        for (; divisor != 0; divisor /= 10) {
            text.Append(static_cast<char>('0' + (value / divisor) % 10));
        }
    }

} /* namespace */

DeviceResult<lib::Box<RtcClock>> RtcClock::Create(Device& device) {
    if (!HAL::Rtc::IsAvailable()) {
        return lib::Err(DeviceError::NotPresent);
    }

    auto clock = lib::Box<RtcClock>::TryMake();
    if (clock.IsNone()) {
        return lib::Err(DeviceError::NoMemory);
    }

    auto node = fs::DeviceFileSystem().Publish(device.Name(), *clock.Value());
    if (node.IsError()) {
        return lib::Err(fs::ToDeviceError(node.Error()));
    }
    clock.Value()->m_node = std::move(node.Value());
    return lib::Ok(std::move(clock.Value()));
}

DeviceResult<std::size_t> RtcClock::Read(lib::Span<std::uint8_t> destination) {
    HAL::Rtc::DateTime now{};
    if (!HAL::Rtc::Read(now) || !now.IsValid()) {
        return lib::Err(DeviceError::HardwareError);
    }

    lib::BasicString<RTC_TEXT_LENGTH> text;
    AppendPadded(text, now.year, 4);
    text.Append('-');
    AppendPadded(text, now.month, 2);
    text.Append('-');
    AppendPadded(text, now.day, 2);
    text.Append('T');
    AppendPadded(text, now.hour, 2);
    text.Append(':');
    AppendPadded(text, now.minute, 2);
    text.Append(':');
    AppendPadded(text, now.second, 2);
    text.Append('\n');

    const std::size_t length = (destination.Size() < text.Length()) ? destination.Size() : text.Length();
    if (length != 0) {
        memcpy(destination.Data(), text.CStr(), length);
    }
    return lib::Ok(length);
}

DeviceResult<std::size_t> RtcClock::Write(lib::Span<const std::uint8_t> /*source*/) {
    return lib::Err(DeviceError::NotSupported);
}

} // namespace aura::kernel::dev
