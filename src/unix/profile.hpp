// Where saves, settings.ini and logs live on Unix hosts.
//
// Default: the user data directory ($XDG_DATA_HOME/NFSHP2, ~/.local/share/NFSHP2).
// Portable: `Saves` beside the executable, selected by a marker file beside it.
// Installs that already keep Saves beside the binary stay portable until a
// settings.ini exists in the user data directory.
#pragma once
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <unistd.h>

namespace hp2 {

inline constexpr char PortableMarkerFilename[]="NFSHP2.portable";

inline bool DirectoryWritable(const std::filesystem::path& directory) noexcept
{
    std::error_code error;
    return std::filesystem::is_directory(directory,error) && access(directory.c_str(),W_OK)==0;
}

// Empty when neither XDG_DATA_HOME nor HOME is set.
inline std::filesystem::path UserDataDirectory()
{
    if(const char* data=std::getenv("XDG_DATA_HOME");data && *data)return std::filesystem::path(data)/"NFSHP2";
    if(const char* home=std::getenv("HOME");home && *home)
        return std::filesystem::path(home)/".local"/"share"/"NFSHP2";
    return {};
}

inline bool PortableRequested(const std::filesystem::path& executableDirectory)
{
    namespace fs=std::filesystem;
    std::error_code error;
    if(fs::exists(executableDirectory/PortableMarkerFilename,error))return true;
    const auto user=UserDataDirectory();
    return fs::exists(executableDirectory/"Saves"/"settings.ini",error) &&
        (user.empty() || !fs::exists(user/"settings.ini",error));
}

inline std::filesystem::path ChooseProfile(const std::filesystem::path& executableDirectory)
{
    const auto portable=executableDirectory/"Saves";
    const auto user=UserDataDirectory();
    if(PortableRequested(executableDirectory) &&
        (DirectoryWritable(portable) || DirectoryWritable(executableDirectory) || user.empty()))return portable;
    return user.empty()?portable:user;
}

// Switches the stored mode. The new directory is seeded with a copy of the
// current one when it has no settings yet; the old one is left untouched.
inline std::filesystem::path SelectProfile(const std::filesystem::path& executableDirectory,bool portable,
    const std::filesystem::path& current)
{
    namespace fs=std::filesystem;
    const auto target=portable?executableDirectory/"Saves":UserDataDirectory();
    if(target.empty())throw std::runtime_error("No user data directory: set HOME or XDG_DATA_HOME");
    if(portable && !DirectoryWritable(executableDirectory) && !DirectoryWritable(target))
        throw std::runtime_error("The game directory is not writable");
    fs::create_directories(target);
    if(fs::weakly_canonical(current)!=fs::weakly_canonical(target) && fs::is_directory(current) &&
        !fs::exists(target/"settings.ini"))
        fs::copy(current,target,fs::copy_options::recursive|fs::copy_options::skip_existing);
    const auto marker=executableDirectory/PortableMarkerFilename;
    if(portable) {if(!std::ofstream(marker))throw std::runtime_error("Could not write "+marker.string());}
    else {std::error_code error;fs::remove(marker,error);}
    return target;
}

}
