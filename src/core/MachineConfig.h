#pragma once
#include "CpuCore.h"
#include "DisplayIdleDetector.h"
#include <cstdint>
#include <cstddef>
#include <array>
#include <string>

// Host GUI preferences are independent of emulated hardware.
struct FrontendFont {
    std::string family="auto",style="auto";
    int size=19;
};
struct FrontendFonts {
    static constexpr int minSize=12,maxSize=32;
    FrontendFont english,japanese;
};

// Installed cards and DIP-selected startup main CPU are independent.
struct MachineConfig {
    static constexpr const char* bundledRom="builtin";
    FrontendFonts frontendFonts;
    // Installed main RAM, shared capacity setting for all CPU cards.
    // The existing default is 1024 KiB; valid sizes are 128 KiB steps.
    std::size_t ramKiB=1024;
    static constexpr int autoSpeed=-1;
    static constexpr unsigned maxCpuSpeed=20;
    unsigned mainSpeed=0;
    bool mainIdleHint=true;
    int displaySpeed=autoSpeed,displaySpeedLimit=autoSpeed;
    DisplayIdleDetector::Mode displayIdle=DisplayIdleDetector::Mode::Auto;
    bool main6809Installed=true;
    CpuType main6809Cpu=CpuType::MC6809;
    std::uint64_t main6809ClockHz=2000000;
    std::string main6809Rom=bundledRom;
    bool main8088Installed=true;
    CpuType main8088Cpu=CpuType::I8088;
    std::uint64_t main8088ClockHz=8000000;
    std::string main8088Rom=bundledRom;
    std::string main8088OptionRom; // empty selects RAM (J1 open)
    enum class MainSelection { Cpu6809, Cpu8088 };
    MainSelection mainSelected=MainSelection::Cpu6809;
    bool z80Installed=true;
    std::uint64_t z80ClockHz=4000000;
    std::uint64_t displayClockHz=2000000;
    CpuType displayCpu=CpuType::MC6809;
    // Initial SDL viewport height, independent of guest video hardware.
    unsigned displayHeight=400;
    enum class DisplayAspect {Crt,Native};
    DisplayAspect displayAspect=DisplayAspect::Crt;
    double displayScale=1.0;
    static constexpr double minDisplayScale=0.5,maxDisplayScale=8.0;
    std::string displayRom=bundledRom;
    std::string ankRom=bundledRom;
    std::string kanjiRom=bundledRom;
    std::string kanji2Rom=bundledRom;
    // Empty paths mean no medium mounted. 2D accepts raw 320 KiB or D88;
    // 2HD accepts raw 77x2x26x256 or 77x2x8x1024, and native D88.
    // Drive indices are physical 0..3.
    // Optional peripherals are opt-in; disabled media paths stay saved.
    bool bubbleEnabled=false,cmtEnabled=false,printerEnabled=false,lightPenEnabled=false;
    std::string printerOutput; // empty = disconnected
    std::string cmtImage; // empty = no cassette mounted
    bool cmtRecord=false; // legacy startup at end of tape
    bool cmtReadOnly=false; // legacy explicit mode=play retains write protection
    std::string romCardImage; // nonempty installs BASIC ROM instead of the 2D FDC
    std::array<std::string,4> floppy2d{};
    std::array<std::string,4> floppy2hd{};
    std::array<std::string,4> hddImages{};
    std::array<std::string,4> bubbleImages{}; // each 128 KiB, 64-byte pages
    double floppySpeed=1.0,hddSpeed=1.0;
    bool hddTimed=false; // independent opt-in MDC timing
    bool floppyHardwareControl=false; // enforce physical motor and density control
    bool floppyTimed=false; // opt-in FDC Type-I mechanical delay
    std::string serial0="pty"; // host endpoint for shared 8251A
    bool serialClocked=false; // opt-in virtual character timing
    bool serialRtsCts=false; // default to TX/RX/GND three-wire operation
    // FD23 boot-device DIP switches SW6..SW8 are active-low.
    // Defaults preserve the existing 0x9f hardware setting.
    bool boot2dFdd=true;
    bool boot2hdFdd=true;
    bool bootHdd=false;
    // BootLoader SW1-2 are active-low in FD23 bits 0-1.
    unsigned dipBootDrive=0;
    bool dipBootBubble=false; // SW5 (active low)
    bool dipBootRom=false; // SW4, ROM boot (active low)
    enum class SerialCd { Ignore, CdAndDsr };
    enum class SerialMode { Async, Sync };
    SerialCd dipSerialCd=SerialCd::Ignore; // Communication SW2
    SerialMode dipSerialMode=SerialMode::Async; // SW3
    unsigned dipSerialBaudSwitches=0; // SW4..8, decimal 0..31 (x=1, o=0)
    unsigned dipSystemDisplayLines=400; // System Select SW1
    std::uint8_t bootDip() const {
        return static_cast<std::uint8_t>(0x04 | (dipBootBubble?0:0x10) | ((~dipBootDrive)&3u) | (dipBootRom?0:0x08) |
            (boot2dFdd?0:0x20) |
            (boot2hdFdd?0:0x40) |
            (bootHdd?0:0x80));
    }
};
// Shared strict decimal parser for INI and CLI speed values.
DisplayIdleDetector::Mode parseDisplayIdle(const std::string& value);
const char* displayIdleName(DisplayIdleDetector::Mode mode);
int parseCpuSpeed(const std::string& value,bool allowAuto);
// Auto speed inherits the main multiplier; auto limit is unlimited.
unsigned resolveDisplaySpeed(unsigned mainSpeed,int speed,int limit);
MachineConfig loadMachineConfig(const std::string& explicitPath="");
MachineConfig parseMachineConfigFile(const std::string& path);

// Per-user writable location. XDG_CONFIG_HOME (absolute) takes precedence
// over HOME/.config; /etc is never used for GUI saves.
std::string userMachineConfigPath();
// Full INI serialization, using canonical section names.
std::string serializeMachineConfig(const MachineConfig& config);
// Atomic replacement in the user's configuration directory (mode 0600).
// The destination is always userMachineConfigPath().
void saveUserMachineConfig(const MachineConfig& config);

// Update just the font keys, preserving other settings/comments. Explicit
// --config is the target when supplied; otherwise use the user XDG file.
void saveFrontendFonts(const FrontendFonts& fonts,const std::string& explicitPath="");
void saveDisplayScale(double scale,const std::string& explicitPath="");
