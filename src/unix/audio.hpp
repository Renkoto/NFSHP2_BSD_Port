#pragma once

#include "bsound/include/bSound.h"

#include <memory>
#include <string>

namespace hp2::posix {
// Software mixer driven by the engine's retained audio request queue. Output
// goes to sndio when built with HP2_AUDIO_SNDIO, otherwise to a silent sink.
class AudioDevice final {
public:
    AudioDevice();
    ~AudioDevice();
    WorldAudioResult Open(bSound& sound);
    WorldAudioResult Pump();
    WorldAudioResult Close();
    // Final output gain, 0..1. It applies from the next mixed block.
    void SetMasterGain(float gain) noexcept;
    const std::string& Error() const noexcept {return error_;}

private:
    struct State;
    std::unique_ptr<State> state_;
    std::string error_;
};
}
