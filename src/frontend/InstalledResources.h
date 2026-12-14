#pragma once
#include "MachineConfig.h"
#include <filesystem>
#include <stdexcept>
#include <string>

namespace fm11 {
namespace fs = std::filesystem;

// On Linux /proc/self/exe follows the actual executable, not argv[0],
// the current directory.
inline fs::path installedResources() {
    std::error_code ec;
    const auto exe=fs::read_symlink("/proc/self/exe",ec);
    if(ec || exe.empty())return {};
    const auto root=(exe.parent_path()/"../share/fm11emu").lexically_normal();
    return fs::is_directory(root,ec)?root:fs::path{};
}

// Build-tree executables use their own generated ROMs, never a ROM
// from a different installed release. Resolve relative to the executable,
// so launching from another working directory works as well.
inline fs::path bundledRomDirectory() {
    std::error_code ec;
    const auto exe=fs::read_symlink("/proc/self/exe",ec);
    if(ec || exe.empty())return {};
    const auto build=exe.parent_path()/"roms"/"compatible";
    if(fs::is_directory(build,ec))return build;
    const auto installed=installedResources();
    return installed.empty()?fs::path{}:installed/"roms";
}

inline bool hasBundledRoms() {
    const auto dir=bundledRomDirectory();
    if(dir.empty())return false;
    for(const auto* name:{"boot6809.bin","boot8088.bin","display6809.bin",
                          "display6309.bin","ank.bin","kanji.bin","kanji2.bin"}) {
        std::error_code ec;
        if(!fs::is_regular_file(dir/name,ec))return false;
    }
    return true;
}

inline constexpr const char* bundledRom=MachineConfig::bundledRom;

inline std::string resolveRom(const std::string& value,const char* filename) {
    if(value!=bundledRom)return value;
    const auto dir=bundledRomDirectory();
    const auto path=dir/filename;
    if(dir.empty() || !fs::is_regular_file(path))
        throw std::runtime_error(std::string("Bundled ROM unavailable: ")+filename+
                                 " (searched "+(dir.empty()?std::string("executable-relative ROM directories"):dir.string())+")");
    return path.string();
}

}
