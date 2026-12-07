// SDL2 settings launcher for the Unix host; the counterpart of the Win32 one.
#pragma once

#include "indep/inc/Flags.hpp"

#include <filesystem>
#include <optional>

namespace hp2 {

// Shows the launcher and edits `settings`, saving to `file` on Save/Play.
// May change launch.profileDirectory (and launch.configuration) when the
// player switches between the user data and portable profile locations.
// Returns true to start the game, false when the player cancelled or only
// configured, and nullopt when no launcher could be shown (no display, no
// usable font); the caller then carries on with the loaded settings.
std::optional<bool> RunLauncher(NativePcSettings& settings,NativeProcessLaunch& launch,
    const std::filesystem::path& file);

}
