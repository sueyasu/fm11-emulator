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

inline constexpr const char* bundledRom="builtin";

inline std::string resolveRom(const std::string& value,const char* filename) {
    if(value!=bundledRom)return value;
    const auto dir=bundledRomDirectory();
    const auto path=dir/filename;
    if(dir.empty() || !fs::is_regular_file(path))
        throw std::runtime_error(std::string("Bundled ROM unavailable: ")+filename+
                                 " (searched "+(dir.empty()?std::string("executable-relative ROM directories"):dir.string())+")");
    return path.string();
}

// Only use bundled defaults when no configuration file exists. In
// particular, an explicit empty path in an existing INI remains empty.
inline bool hasSavedConfig(const std::string& explicitPath) {
    if(!explicitPath.empty())return true;
    std::error_code ec;
    const auto user=userMachineConfigPath();
    if(!user.empty() && fs::exists(user,ec))return true;
    ec.clear();
    return fs::exists("/etc/fm11emu.conf",ec);
}

inline void setBundledDefaults(MachineConfig& cfg,const std::string& explicitPath) {
    if(!hasBundledRoms() || hasSavedConfig(explicitPath))return;
    // Fresh installed-package startup exposes every supported CPU card.
    // Keep the 6809 as the DIP-selected boot master; FD05 selects Z80.
    cfg.main6809Installed=true;
    cfg.main8088Installed=true;
    cfg.z80Installed=true;
    cfg.mainSelected=MachineConfig::MainSelection::Cpu6809;
    cfg.main6809Rom=bundledRom;
    cfg.main8088Rom=bundledRom;
    cfg.displayRom=bundledRom;
    cfg.ankRom=bundledRom;
    cfg.kanjiRom=bundledRom;
    cfg.kanji2Rom=bundledRom;
}
}
