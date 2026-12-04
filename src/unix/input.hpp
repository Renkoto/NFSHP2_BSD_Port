#pragma once

#include "indep/inc/CarDriver.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

union SDL_Event;

namespace hp2 {
// SDL2 keyboard and GameController owner for Unix hosts. It feeds the same
// native input timeline, action scanners and menu mapping as the Windows
// device; key codes keep the Win32 virtual-key values used by the settings.
class UnixInputDevice final {
public:
    explicit UnixInputDevice(const platform::NativeInputSettings& settings={});
    ~UnixInputDevice();
    UnixInputDevice(const UnixInputDevice&)=delete;
    UnixInputDevice& operator=(const UnixInputDevice&)=delete;

    // Keyboard, text, focus and controller hot-plug events. Other events are ignored.
    void HandleEvent(const SDL_Event& event) noexcept;
    void Poll(bool suppressEnter);
    void BeginStep(platform::NativeInputTimeline::Clock::time_point boundary);
    void SetMenuInput(bool menu,bool pause,bool split) noexcept;
    void SetReplayInput(bool enabled) noexcept;
    void UseKeyboardPrompts() noexcept;
    void SetSettings(const platform::NativeInputSettings& settings);
    platform::NativePromptDevice PromptDevice() const noexcept;
    platform::NativePromptDevice GamepadPromptDevice(std::int32_t port) const noexcept;
    std::string DeviceName(std::int32_t port) const;
    void BeginBindingCapture(std::int32_t port) noexcept;
    std::uint16_t CapturedKey() const noexcept;
    platform::NativeInputTimeline::Clock::time_point EventTime(std::uint32_t milliseconds) const;
    int32_t ReadInput(int32_t port,JoystickControls& destination);
    void SetRumble(int32_t port,uint8_t small,uint8_t large);
    bool Focused() const noexcept;

private:
    struct Storage;
    std::unique_ptr<Storage> storage_;
};
}
