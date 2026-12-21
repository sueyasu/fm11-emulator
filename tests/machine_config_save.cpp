#include "MachineConfig.h"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

int main() {
    char folder[]="/tmp/fm11-stage4-config-XXXXXX";
    const char* root=::mkdtemp(folder);
    if(!root)return 1;
    const std::filesystem::path home(root);
    if(::setenv("HOME",root,1)!=0)return 2;
    ::unsetenv("XDG_CONFIG_HOME");
    if(userMachineConfigPath()!=(home/".config/fm11emu/fm11emu.conf").string())return 3;

    MachineConfig cfg;
    if(!cfg.floppyHardwareControl || cfg.floppyTimed)return 39;
    if(cfg.bubbleEnabled || cfg.cmtEnabled || cfg.printerEnabled || cfg.lightPenEnabled)return 37;
    cfg.bubbleEnabled=true;cfg.cmtEnabled=true;cfg.printerEnabled=true;cfg.lightPenEnabled=true;
    cfg.bubbleImages[0]="saved.bub";cfg.cmtImage="saved.t77";cfg.printerOutput="saved.raw";
    cfg.main6809Installed=true; cfg.main6809Cpu=CpuType::HD6309;
    cfg.main6809ClockHz=3000000;cfg.main6809Rom="main6809.rom";
    cfg.main8088Installed=true;cfg.main8088Cpu=CpuType::NECV20;
    cfg.main8088ClockHz=8000000;cfg.main8088Rom="main8088.rom";cfg.main8088OptionRom="option.rom";
    cfg.mainSelected=MachineConfig::MainSelection::Cpu8088;
    cfg.z80Installed=true;cfg.z80ClockHz=4000000;
    cfg.displayCpu=CpuType::HD6309;cfg.displayClockHz=3000000;
    cfg.mainSpeed=7;cfg.mainIdleHint=false;cfg.displaySpeed=0;cfg.displaySpeedLimit=12;
    cfg.displayIdle=DisplayIdleDetector::Mode::Off;
    cfg.displayRom="display.rom";cfg.ankRom="ank.rom";
    cfg.kanjiRom="kanji1.rom";cfg.kanji2Rom="kanji2.rom";
    cfg.ramKiB=384;cfg.displayHeight=200;
    cfg.displayAspect=MachineConfig::DisplayAspect::Native;
    cfg.displayScale=1.5;
    cfg.floppy2d={"a.d88","b.d88","","d.d88"};
    cfg.floppy2hd={"hd0.d88","","hd2.d88",""};
    cfg.hddImages={"hdd.raw","hdd1.raw","","hdd3.raw"};cfg.hddTimed=true;cfg.floppyTimed=true;cfg.floppyHardwareControl=true;
    cfg.floppySpeed=2.5;cfg.hddSpeed=0.5;
    cfg.serial0="/dev/ttyUSB0";cfg.serialClocked=false;cfg.serialRtsCts=true;
    cfg.boot2dFdd=false;cfg.boot2hdFdd=true;cfg.bootHdd=true;
    cfg.dipBootDrive=3;cfg.dipBootBubble=true;cfg.dipBootRom=true;
    cfg.dipSerialCd=MachineConfig::SerialCd::CdAndDsr;
    cfg.dipSerialMode=MachineConfig::SerialMode::Sync;
    cfg.dipSerialBaudSwitches=27;cfg.dipSystemDisplayLines=200;

    saveUserMachineConfig(cfg);
    const auto local=userMachineConfigPath();
    struct stat metadata{};
    if(::stat(local.c_str(),&metadata)!=0 || (metadata.st_mode&0777)!=0600)return 4;
    auto roundtrip=loadMachineConfig();
    if(!roundtrip.bubbleEnabled || !roundtrip.cmtEnabled || !roundtrip.printerEnabled || !roundtrip.lightPenEnabled ||
       roundtrip.bubbleImages[0]!="saved.bub" || roundtrip.cmtImage!="saved.t77" || roundtrip.printerOutput!="saved.raw")return 38;
    if(!roundtrip.dipBootRom || !roundtrip.dipBootBubble)return 28;
    if(roundtrip.main8088OptionRom!=cfg.main8088OptionRom || !MachineConfig{}.main8088OptionRom.empty())return 36;
    if(serializeMachineConfig(roundtrip)!=serializeMachineConfig(cfg))return 5;
    if(roundtrip.mainSpeed!=7 || roundtrip.mainIdleHint || roundtrip.displaySpeed!=0 || roundtrip.displaySpeedLimit!=12 ||
       roundtrip.displayIdle!=DisplayIdleDetector::Mode::Off)return 19;
    if(MachineConfig{}.displayIdle!=DisplayIdleDetector::Mode::Auto)return 20;
    auto autoLimit=cfg;
    autoLimit.displayAspect=MachineConfig::DisplayAspect::Crt;
    autoLimit.mainSpeed=0;autoLimit.displaySpeed=-1;autoLimit.displaySpeedLimit=-1;
    saveUserMachineConfig(autoLimit);
    const auto autoRoundtrip=loadMachineConfig();
    if(autoRoundtrip.displayAspect!=MachineConfig::DisplayAspect::Crt || autoRoundtrip.displaySpeedLimit!=-1 || autoRoundtrip.displaySpeed!=-1 ||
       resolveDisplaySpeed(autoRoundtrip.mainSpeed,autoRoundtrip.displaySpeed,
                           autoRoundtrip.displaySpeedLimit)!=0)return 23;
    for(const char* mode:{"off","auto"})
        if(std::string(displayIdleName(parseDisplayIdle(mode)))!=mode)return 21;
    if(parseDisplayIdle("heuristic")!=DisplayIdleDetector::Mode::Auto ||
       std::string(displayIdleName(parseDisplayIdle("heuristic")))!="auto")return 29;
    try {(void)parseDisplayIdle("unknown");return 22;}
    catch(const std::invalid_argument&) {}

    // Atomic overwrite, no stale values from the old version.
    cfg.floppyHardwareControl=false;
    cfg.ramKiB=1024;cfg.main8088OptionRom.clear();cfg.floppy2d[0].clear();cfg.hddImages[0].clear();cfg.hddImages[3].clear();
    saveUserMachineConfig(cfg);
    roundtrip=loadMachineConfig();
    if(roundtrip.floppyHardwareControl || serializeMachineConfig(roundtrip)!=serializeMachineConfig(cfg))return 6;

    // XDG_CONFIG_HOME has higher priority than HOME/.config.
    const auto xdg=home/"custom-config";
    if(::setenv("XDG_CONFIG_HOME",xdg.c_str(),1)!=0)return 7;
    if(userMachineConfigPath()!=(xdg/"fm11emu/fm11emu.conf").string())return 8;
    cfg.ramKiB=512;
    saveUserMachineConfig(cfg);
    if(loadMachineConfig().ramKiB!=512)return 9;
    if(parseMachineConfigFile(local).ramKiB!=1024)return 10;

    // An invalid relative XDG location falls back to the HOME location.
    if(::setenv("XDG_CONFIG_HOME","relative",1)!=0)return 11;
    if(userMachineConfigPath()!=local || loadMachineConfig().ramKiB!=1024)return 12;

    // Explicit --config remains highest priority, but not the save target.
    const auto explicitConfig=home/"explicit.conf";
    {std::ofstream out(explicitConfig);out<<"[memory]\nram_kib=256\n";}
    if(loadMachineConfig(explicitConfig.string()).ramKiB!=256)return 13;
    if(loadMachineConfig().ramKiB!=1024)return 14;

    // Invalid configurations are rejected before touching an existing file.
    const auto before=serializeMachineConfig(loadMachineConfig());
    cfg.main8088Installed=false;
    try {saveUserMachineConfig(cfg);return 15;}
    catch(const std::invalid_argument&) {}
    if(serializeMachineConfig(loadMachineConfig())!=before)return 16;
    cfg.main8088Installed=true;
    cfg.main6809Rom="invalid#filename.rom";
    try {saveUserMachineConfig(cfg);return 17;}
    catch(const std::invalid_argument&) {}
    if(serializeMachineConfig(loadMachineConfig())!=before)return 18;

    // Font saves affect only the requested config, and preserve hardware.
    FrontendFonts fonts;
    fonts.english={"DejaVu Sans","Book",22};
    fonts.japanese={"Noto Sans CJK JP","Regular",26};
    saveFrontendFonts(fonts,explicitConfig.string());
    const auto explicitFonts=loadMachineConfig(explicitConfig.string());
    if(explicitFonts.ramKiB!=256 || explicitFonts.frontendFonts.english.size!=22 ||
       explicitFonts.frontendFonts.japanese.family!="Noto Sans CJK JP" ||
       explicitFonts.frontendFonts.japanese.size!=26)return 24;
    saveFrontendFonts(fonts);
    auto fontRoundtrip=loadMachineConfig();
    if(fontRoundtrip.ramKiB!=1024 || fontRoundtrip.frontendFonts.english.family!="DejaVu Sans" ||
       fontRoundtrip.frontendFonts.japanese.style!="Regular")return 25;
    cfg.main6809Rom="main6809.rom";
    saveUserMachineConfig(cfg);
    if(loadMachineConfig().frontendFonts.japanese.size!=26)return 26;
    {std::ofstream out(explicitConfig);out<<"[frontend]\nfont_size = 999\nja_font_size = bad\n";}
    if(loadMachineConfig(explicitConfig.string()).frontendFonts.english.size!=19 ||
       loadMachineConfig(explicitConfig.string()).frontendFonts.japanese.size!=19)return 27;
    // Scale-only save preserves unrelated settings and comments.
    {std::ofstream out(explicitConfig);out<<"# preserved\n[memory]\nram_kib=256\n[display]\naspect=native\nscale=1\n";}
    saveDisplayScale(1.75,explicitConfig.string());
    const auto scaled=loadMachineConfig(explicitConfig.string());
    if(scaled.displayScale!=1.75 || scaled.ramKiB!=256 ||
       scaled.displayAspect!=MachineConfig::DisplayAspect::Native)return 30;
    {std::ifstream in(explicitConfig);std::string data((std::istreambuf_iterator<char>(in)),{});
     if(data.find("# preserved")==std::string::npos)return 31;}
    try {saveDisplayScale(0,explicitConfig.string());return 32;}
    catch(const std::invalid_argument&) {}
    if(loadMachineConfig(explicitConfig.string()).displayScale!=1.75)return 33;
    // A partial preference-only INI must inherit exactly the normal defaults.
    {std::ofstream out(explicitConfig);out<<"[display]\nscale=2\n";}
    const auto partial=loadMachineConfig(explicitConfig.string());
    auto expected=MachineConfig{};
    expected.displayScale=2;
    if(serializeMachineConfig(partial)!=serializeMachineConfig(expected))return 34;
    {std::ofstream out(explicitConfig);out<<"[display_cpu]\nrom=/custom/display.rom\nank_rom=\nkanji_rom=\n";}
    const auto custom=loadMachineConfig(explicitConfig.string());
    if(custom.displayRom!="/custom/display.rom" || !custom.ankRom.empty() ||
       !custom.kanjiRom.empty() || custom.kanji2Rom!="builtin")return 35;
    // Paths remain intact with every optional peripheral disabled.
    cfg.bubbleEnabled=cfg.cmtEnabled=cfg.printerEnabled=cfg.lightPenEnabled=false;
    saveUserMachineConfig(cfg);
    const auto disabled=loadMachineConfig();
    if(disabled.bubbleEnabled || disabled.cmtEnabled || disabled.printerEnabled || disabled.lightPenEnabled ||
       disabled.bubbleImages!=cfg.bubbleImages || disabled.cmtImage!=cfg.cmtImage ||
       disabled.printerOutput!=cfg.printerOutput)return 39;
    // Legacy INI files lacking enable switches inherit the new defaults,
    // but explicit settings in an existing [hardware] section are respected.
    {std::ofstream out(explicitConfig);out<<"[bubble]\ndrive0=old.bub\n[cmt]\nimage=old.t77\n[printer]\noutput=old.raw\n";}
    const auto legacy=loadMachineConfig(explicitConfig.string());
    if(legacy.bubbleEnabled || legacy.cmtEnabled || legacy.printerEnabled || legacy.lightPenEnabled ||
       legacy.bubbleImages[0]!="old.bub" || legacy.cmtImage!="old.t77" || legacy.printerOutput!="old.raw")return 40;
    {std::ofstream out(explicitConfig,std::ios::app);out<<"[hardware]\ncmt=true\nprinter=true\nlight_pen=false\n";}
    const auto previous=loadMachineConfig(explicitConfig.string());
    if(previous.bubbleEnabled || !previous.cmtEnabled || !previous.printerEnabled || previous.lightPenEnabled ||
       previous.bubbleImages!=legacy.bubbleImages)return 41;
    std::filesystem::remove_all(home);
    return 0;
}
