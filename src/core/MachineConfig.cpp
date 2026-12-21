#include "MachineConfig.h"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cmath>
#include <iomanip>
#include <fstream>
#include <sstream>
#include <filesystem>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>
#include <stdexcept>
#include <string>

namespace {
std::string trim(const std::string& s) {
    const auto valid=[](unsigned char c){return !std::isspace(c);};
    const auto first=std::find_if(s.begin(),s.end(),valid);
    if(first==s.end())return {};
    return std::string(first,std::find_if(s.rbegin(),s.rend(),valid).base());
}
double diskSpeed(const std::string& s) {
    std::size_t end=0;
    const auto value=std::stod(s,&end);
    if(end!=s.size() || !std::isfinite(value) || value<0.1 || value>100)
        throw std::invalid_argument("disk speed must be 0.1..100");
    return value;
}
bool validDisplayScale(double scale) {
    return std::isfinite(scale) && scale>=MachineConfig::minDisplayScale &&
           scale<=MachineConfig::maxDisplayScale;
}
double parseDisplayScale(const std::string& value) {
    std::size_t end=0;
    const double scale=std::stod(value,&end);
    if(end!=value.size() || !validDisplayScale(scale))
        throw std::invalid_argument("display.scale must be 0.5..8");
    return scale;
}
std::string displayScaleText(double scale) {
    if(!validDisplayScale(scale))throw std::invalid_argument("display.scale must be 0.5..8");
    std::ostringstream out;
    out<<std::setprecision(17)<<scale;
    return out.str();
}
bool boolean(const std::string& s) {
    if(s=="true")return true;
    if(s=="false")return false;
    throw std::invalid_argument("expected true or false");
}
std::uint64_t clockHz(const std::string& s) {
    if(s.empty() || !std::all_of(s.begin(),s.end(),[](unsigned char c){return std::isdigit(c);}))
        throw std::invalid_argument("clock_hz must be decimal digits");
    std::size_t end=0;
    const auto hz=std::stoull(s,&end,10);
    if(end!=s.size() || hz==0 || hz>1000000000ULL)
        throw std::invalid_argument("clock_hz must be 1..1000000000");
    return hz;
}
std::size_t ramKiB(const std::string& value) {
    if(value.empty() || !std::all_of(value.begin(),value.end(),
          [](unsigned char c){return std::isdigit(c);}))
        throw std::invalid_argument("memory.ram_kib must be a decimal integer");
    std::size_t consumed=0;
    const auto kib=std::stoull(value,&consumed,10);
    if(consumed!=value.size() || kib<128 || kib>1024 || kib%128!=0)
        throw std::invalid_argument("memory.ram_kib must be 128..1024 in steps of 128");
    return static_cast<std::size_t>(kib);
}
unsigned dipDrive(const std::string& value) {
    if(value.size()!=1 || value[0]<'0' || value[0]>'3')
        throw std::invalid_argument("DIPSW.boot_drive must be 0..3");
    return unsigned(value[0]-'0');
}
unsigned dipBaud(const std::string& value) {
    if(value.empty() || value.size()>2 ||
       !std::all_of(value.begin(),value.end(),[](unsigned char ch){return std::isdigit(ch);}))
        throw std::invalid_argument("DIPSW.serial_baud_sw4_8 must be decimal 0..31");
    const auto number=std::stoul(value);
    if(number>31)
        throw std::invalid_argument("DIPSW.serial_baud_sw4_8 must be decimal 0..31");
    return static_cast<unsigned>(number);
}
int fontSize(const std::string& value) {
    if(value.size()!=2 || value[0]<'0' || value[0]>'9' ||
       value[1]<'0' || value[1]>'9')return 19;
    const int n=(value[0]-'0')*10+value[1]-'0';
    return n>=FrontendFonts::minSize && n<=FrontendFonts::maxSize?n:19;
}
std::string fontName(const std::string& value) {
    return value.empty()?"auto":value;
}
std::array<std::pair<std::string,std::string>,6> fontFields(const FrontendFonts& fonts) {
    for(const auto* font:{&fonts.english,&fonts.japanese}) {
        if(font->size<FrontendFonts::minSize || font->size>FrontendFonts::maxSize)
            throw std::invalid_argument("GUI font size must be 12..32");
        for(const auto* name:{&font->family,&font->style})
            if(name->empty() || trim(*name)!=*name || name->find_first_of("\r\n#;")!=std::string::npos)
                throw std::invalid_argument("invalid GUI font name");
    }
    return {{{"font_family",fonts.english.family},{"font_style",fonts.english.style},
             {"font_size",std::to_string(fonts.english.size)},
             {"ja_font_family",fonts.japanese.family},{"ja_font_style",fonts.japanese.style},
             {"ja_font_size",std::to_string(fonts.japanese.size)}}};
}
bool exists(const std::string& path) {
    std::ifstream stream(path);
    return stream.good();
}
}
DisplayIdleDetector::Mode parseDisplayIdle(const std::string& value) {
    using Mode=DisplayIdleDetector::Mode;
    if(value=="off")return Mode::Off;
    if(value=="auto")return Mode::Auto;
    if(value=="heuristic")return Mode::Auto; // legacy configuration
    throw std::invalid_argument("display_cpu.idle must be off or auto");
}
const char* displayIdleName(DisplayIdleDetector::Mode mode) {
    using Mode=DisplayIdleDetector::Mode;
    switch(mode) {
        case Mode::Off:return "off";
        case Mode::Auto:return "auto";
    }
    throw std::invalid_argument("invalid display idle mode");
}
int parseCpuSpeed(const std::string& value,bool allowAuto) {
    if(allowAuto && value=="auto")return MachineConfig::autoSpeed;
    if(value.empty() || !std::all_of(value.begin(),value.end(),
       [](unsigned char c){return c>='0' && c<='9';}))
        throw std::invalid_argument(allowAuto?"CPU speed must be auto or 0..20":"CPU speed must be 0..20");
    unsigned number=0;
    for(char c:value) {
        number=number*10+unsigned(c-'0');
        if(number>MachineConfig::maxCpuSpeed)
            throw std::invalid_argument("CPU speed must be 0..20");
    }
    return static_cast<int>(number);
}
unsigned resolveDisplaySpeed(unsigned mainSpeed,int speed,int limit) {
    const auto valid=[](int n){return n>=MachineConfig::autoSpeed && n<=int(MachineConfig::maxCpuSpeed);};
    if(mainSpeed>MachineConfig::maxCpuSpeed || !valid(speed) || !valid(limit))
        throw std::invalid_argument("invalid CPU speed policy");
    const unsigned requested=speed==MachineConfig::autoSpeed?mainSpeed:unsigned(speed);
    // Auto and explicit zero both mean no additional ceiling, for every ROM.
    const unsigned ceiling=limit==MachineConfig::autoSpeed?0u:unsigned(limit);
    if(!requested)return ceiling;
    if(!ceiling)return requested;
    return std::min(requested,ceiling);
}
MachineConfig parseMachineConfigFile(const std::string& path) {
    std::ifstream stream(path);
    if(!stream)throw std::runtime_error("cannot open config: "+path);
    MachineConfig cfg;
    std::string section,line;
    unsigned number=0;
    bool legacyMain=false,legacyBoot=false,dipswMain=false,dipswBoot=false;
    bool legacyHdd=false,indexedHdd0=false;
    while(std::getline(stream,line)) {
        ++number;
        const auto comment=line.find_first_of("#;");
        if(comment!=std::string::npos)line.erase(comment);
        line=trim(line);
        if(line.empty())continue;
        try {
            if(line.front()=='[' && line.back()==']') {
                section=trim(line.substr(1,line.size()-2));
                if(section!="main" && section!="main_cpu" && section!="main_6809" &&
                   section!="main_8088" && section!="optional_cpu" &&
                   section!="display_cpu" && section!="floppy_2d" &&
                   section!="floppy_2hd" && section!="hdd" && section!="rom_card" && section!="cmt" && section!="printer" && section!="bubble" &&
                   section!="boot" && section!="DIPSW" &&
                   section!="display" && section!="memory" && section!="serial" && section!="floppy" && section!="frontend" && section!="hardware")
                    throw std::invalid_argument("unknown section ["+section+"]");
                continue;
            }
            const auto equals=line.find('=');
            if(equals==std::string::npos || section.empty())
                throw std::invalid_argument("expected section and key=value");
            const auto key=trim(line.substr(0,equals));
            const auto value=trim(line.substr(equals+1));
            bool handled=true;
            if(section=="frontend") {
                auto& en=cfg.frontendFonts.english;
                auto& ja=cfg.frontendFonts.japanese;
                if(key=="font_family")en.family=fontName(value);
                else if(key=="font_style")en.style=fontName(value);
                else if(key=="font_size")en.size=fontSize(value);
                else if(key=="ja_font_family")ja.family=fontName(value);
                else if(key=="ja_font_style")ja.style=fontName(value);
                else if(key=="ja_font_size")ja.size=fontSize(value);
                else handled=false;
            } else if(section=="hardware") {
                if(key=="bubble")cfg.bubbleEnabled=boolean(value);
                else if(key=="cmt")cfg.cmtEnabled=boolean(value);
                else if(key=="printer")cfg.printerEnabled=boolean(value);
                else if(key=="light_pen")cfg.lightPenEnabled=boolean(value);
                else handled=false;
            } else if(section=="DIPSW") {
                if(key=="main_cpu") {
                    if(legacyMain)throw std::invalid_argument("cannot mix [DIPSW].main_cpu with [main].active");
                    dipswMain=true;
                    if(value=="6809")cfg.mainSelected=MachineConfig::MainSelection::Cpu6809;
                    else if(value=="8088")cfg.mainSelected=MachineConfig::MainSelection::Cpu8088;
                    else throw std::invalid_argument("DIPSW.main_cpu must be 6809 or 8088");
                } else if(key=="2D_FDD" || key=="2HD_FDD" || key=="HDD") {
                    if(legacyBoot)throw std::invalid_argument("cannot mix [DIPSW] boot switches with [boot]");
                    dipswBoot=true;
                    if(key=="2D_FDD")cfg.boot2dFdd=boolean(value);
                    else if(key=="2HD_FDD")cfg.boot2hdFdd=boolean(value);
                    else cfg.bootHdd=boolean(value);
                } else if(key=="boot_drive")cfg.dipBootDrive=dipDrive(value);
                else if(key=="bubble")cfg.dipBootBubble=boolean(value);
                else if(key=="rom_boot")cfg.dipBootRom=boolean(value);
                else if(key=="serial_cd") {
                    if(value=="ignore")cfg.dipSerialCd=MachineConfig::SerialCd::Ignore;
                    else if(value=="cd_dsr")cfg.dipSerialCd=MachineConfig::SerialCd::CdAndDsr;
                    else throw std::invalid_argument("serial_cd must be ignore or cd_dsr");
                } else if(key=="serial_mode") {
                    if(value=="async")cfg.dipSerialMode=MachineConfig::SerialMode::Async;
                    else if(value=="sync")cfg.dipSerialMode=MachineConfig::SerialMode::Sync;
                    else throw std::invalid_argument("serial_mode must be async or sync");
                } else if(key=="serial_baud_sw4_8")cfg.dipSerialBaudSwitches=dipBaud(value);
                else if(key=="display_lines") {
                    if(value=="200")cfg.dipSystemDisplayLines=200;
                    else if(value=="400")cfg.dipSystemDisplayLines=400;
                    else throw std::invalid_argument("display_lines must be 200 or 400");
                } else handled=false;
            } else if(section=="main") {
                if(dipswMain)throw std::invalid_argument("cannot mix [main].active with [DIPSW].main_cpu");
                legacyMain=true;
                if(key!="active")handled=false;
                else if(value=="6809")cfg.mainSelected=MachineConfig::MainSelection::Cpu6809;
                else if(value=="8088")cfg.mainSelected=MachineConfig::MainSelection::Cpu8088;
                else throw std::invalid_argument("main.active must be 6809 or 8088");
            } else if(section=="main_cpu") {
                if(key=="speed")cfg.mainSpeed=unsigned(parseCpuSpeed(value,false));
                else if(key=="idle") {
                    if(value=="auto")cfg.mainIdleHint=true;
                    else if(value=="off")cfg.mainIdleHint=false;
                    else throw std::invalid_argument("main_cpu.idle must be off or auto");
                } else handled=false;
            } else if(section=="main_6809") {
                if(key=="installed")cfg.main6809Installed=boolean(value);
                else if(key=="cpu") {
                    if(value=="6809")cfg.main6809Cpu=CpuType::MC6809;
                    else if(value=="6309")cfg.main6809Cpu=CpuType::HD6309;
                    else throw std::invalid_argument("main_6809.cpu must be 6809 or 6309");
                } else if(key=="clock_hz")cfg.main6809ClockHz=clockHz(value);
                else if(key=="rom")cfg.main6809Rom=value;
                else handled=false;
            } else if(section=="main_8088") {
                if(key=="installed")cfg.main8088Installed=boolean(value);
                else if(key=="cpu") {
                    if(value=="8088")cfg.main8088Cpu=CpuType::I8088;
                    else if(value=="v20")cfg.main8088Cpu=CpuType::NECV20;
                    else throw std::invalid_argument("main_8088.cpu must be 8088 or v20");
                } else if(key=="clock_hz")cfg.main8088ClockHz=clockHz(value);
                else if(key=="rom")cfg.main8088Rom=value;
                else if(key=="option_rom")cfg.main8088OptionRom=value;
                else handled=false;
            } else if(section=="optional_cpu") {
                if(key=="type") {
                    if(value=="none")cfg.z80Installed=false;
                    else if(value=="z80")cfg.z80Installed=true;
                    else throw std::invalid_argument("optional_cpu.type must be none or z80");
                } else if(key=="clock_hz")cfg.z80ClockHz=clockHz(value);
                else handled=false;
            } else if(section=="cmt") {
                if(key=="image")cfg.cmtImage=value;
                else if(key=="mode") {
                    if(value=="play" || value=="auto" || value=="record") {
                        cfg.cmtRecord=value=="record";
                        cfg.cmtReadOnly=value=="play";
                    }
                    else throw std::invalid_argument("cmt.mode must be auto, play or record");
                } else handled=false;
            } else if(section=="bubble") {
                if(key.size()==6 && key.compare(0,5,"drive")==0 && key[5]>='0' && key[5]<='3')
                    cfg.bubbleImages[key[5]-'0']=value;
                else handled=false;
            } else if(section=="printer") {
                if(key=="output")cfg.printerOutput=value;
                else handled=false;
            } else if(section=="rom_card") {
                if(key=="image")cfg.romCardImage=value;
                else handled=false;
            } else if(section=="floppy_2d" || section=="floppy_2hd") {
                // Each section maps a physical drive index to a host image.
                if(key.size()!=6 || key.substr(0,5)!="drive" ||
                   key[5]<'0' || key[5]>'3')
                    throw std::invalid_argument("floppy key must be drive0..drive3");
                auto& slots=section=="floppy_2d"?cfg.floppy2d:cfg.floppy2hd;
                slots[key[5]-'0']=value;
            } else if(section=="boot") {
                if(dipswBoot)throw std::invalid_argument("cannot mix [boot] with [DIPSW] boot switches");
                legacyBoot=true;
                if(key=="2D_FDD")cfg.boot2dFdd=boolean(value);
                else if(key=="2HD_FDD")cfg.boot2hdFdd=boolean(value);
                else if(key=="HDD")cfg.bootHdd=boolean(value);
                else handled=false;
            } else if(section=="floppy") {
                if(key=="speed")cfg.floppySpeed=diskSpeed(value);
                else if(key=="hardware_control")cfg.floppyHardwareControl=boolean(value);
                else if(key=="timing") {
                    if(value=="fast")cfg.floppyTimed=false;
                    else if(value=="timed")cfg.floppyTimed=true;
                    else throw std::invalid_argument("floppy.timing must be fast or timed");
                } else handled=false;
            } else if(section=="serial") {
                if(key=="flow_control") {
                    if(value=="none")cfg.serialRtsCts=false;
                    else if(value=="rtscts")cfg.serialRtsCts=true;
                    else throw std::invalid_argument(
                        "serial.flow_control must be none or rtscts");
                } else if(key=="timing") {
                    if(value=="immediate")cfg.serialClocked=false;
                    else if(value=="clocked")cfg.serialClocked=true;
                    else throw std::invalid_argument(
                        "serial.timing must be immediate or clocked");
                } else if(key!="serial0")handled=false;
                else if(value=="pty" || value=="none" ||
                        (value.size()>5 && value.compare(0,5,"/dev/")==0))
                    cfg.serial0=value;
                else throw std::invalid_argument(
                    "serial.serial0 must be pty, none or an absolute /dev/ path");
            } else if(section=="hdd") {
                if(key=="image") {
                    if(indexedHdd0)throw std::invalid_argument("cannot mix hdd.image and hdd.drive0");
                    legacyHdd=true;
                    cfg.hddImages[0]=value;
                } else if(key.size()==6 && key.substr(0,5)=="drive" &&
                          key[5]>='0' && key[5]<='3') {
                    if(key[5]=='0') {
                        if(legacyHdd)throw std::invalid_argument("cannot mix hdd.image and hdd.drive0");
                        indexedHdd0=true;
                    }
                    cfg.hddImages[key[5]-'0']=value;
                }
                else if(key=="speed")cfg.hddSpeed=diskSpeed(value);
                else if(key=="timing") {
                    if(value=="fast")cfg.hddTimed=false;
                    else if(value=="timed")cfg.hddTimed=true;
                    else throw std::invalid_argument("hdd.timing must be fast or timed");
                } else handled=false;
            } else if(section=="memory") {
                if(key=="ram_kib")cfg.ramKiB=ramKiB(value);
                else handled=false;
            } else if(section=="display") {
                if(key=="height") {
                    if(value=="200")cfg.displayHeight=200;
                    else if(value=="400")cfg.displayHeight=400;
                    else throw std::invalid_argument("display.height must be 200 or 400");
                } else if(key=="aspect") {
                    if(value=="crt")cfg.displayAspect=MachineConfig::DisplayAspect::Crt;
                    else if(value=="native")cfg.displayAspect=MachineConfig::DisplayAspect::Native;
                    else throw std::invalid_argument("display.aspect must be crt or native");
                } else if(key=="scale")cfg.displayScale=parseDisplayScale(value);
                else handled=false;
            } else if(section=="display_cpu") {
                if(key=="cpu") {
                    if(value=="6809")cfg.displayCpu=CpuType::MC6809;
                    else if(value=="6309")cfg.displayCpu=CpuType::HD6309;
                    else throw std::invalid_argument("display_cpu.cpu must be 6809 or 6309");
                } else if(key=="clock_hz")cfg.displayClockHz=clockHz(value);
                else if(key=="speed")cfg.displaySpeed=parseCpuSpeed(value,true);
                else if(key=="speed_limit")cfg.displaySpeedLimit=parseCpuSpeed(value,true);
                else if(key=="idle")cfg.displayIdle=parseDisplayIdle(value);
                else if(key=="rom")cfg.displayRom=value;
                else if(key=="ank_rom")cfg.ankRom=value;
                else if(key=="kanji_rom")cfg.kanjiRom=value;
                else if(key=="kanji2_rom")cfg.kanji2Rom=value;
                else handled=false;
            }
            if(!handled)throw std::invalid_argument("unknown setting ["+section+"]."+key);
        } catch(const std::exception& e) {
            throw std::runtime_error(path+":"+std::to_string(number)+": "+e.what());
        }
    }
    if(stream.bad())throw std::runtime_error("error reading config: "+path);
    if(!cfg.main6809Installed && !cfg.main8088Installed)
        throw std::runtime_error(path+": no main CPU card installed");
    if(cfg.mainSelected==MachineConfig::MainSelection::Cpu6809 && !cfg.main6809Installed)
        throw std::runtime_error(path+": selected main 6809 card not installed");
    if(cfg.mainSelected==MachineConfig::MainSelection::Cpu8088 && !cfg.main8088Installed)
        throw std::runtime_error(path+": selected main 8088 card not installed");
    if(cfg.cmtImage.empty() && cfg.cmtRecord)
        throw std::invalid_argument("cmt.mode=record requires cmt.image");
    return cfg;
}
MachineConfig loadMachineConfig(const std::string& explicitPath) {
    if(!explicitPath.empty())return parseMachineConfigFile(explicitPath);
    const auto userPath=userMachineConfigPath();
    if(!userPath.empty() && exists(userPath))return parseMachineConfigFile(userPath);
    if(exists("/etc/fm11emu.conf"))return parseMachineConfigFile("/etc/fm11emu.conf");
    return {};
}


std::string userMachineConfigPath() {
    if(const char* xdg=std::getenv("XDG_CONFIG_HOME")) {
        // XDG Base Directory: only absolute paths are valid.
        if(*xdg=='/')return (std::filesystem::path(xdg)/"fm11emu"/"fm11emu.conf").string();
    }
    if(const char* home=std::getenv("HOME")) {
        if(*home=='/')return (std::filesystem::path(home)/".config"/"fm11emu"/"fm11emu.conf").string();
    }
    return {};
}

std::string serializeMachineConfig(const MachineConfig& cfg) {
    if(!cfg.main6809Installed && !cfg.main8088Installed)
        throw std::invalid_argument("at least one main CPU card is required");
    if((cfg.mainSelected==MachineConfig::MainSelection::Cpu6809 && !cfg.main6809Installed) ||
       (cfg.mainSelected==MachineConfig::MainSelection::Cpu8088 && !cfg.main8088Installed))
        throw std::invalid_argument("the selected main CPU card is not installed");
    if(cfg.ramKiB<128 || cfg.ramKiB>1024 || cfg.ramKiB%128 ||
       (cfg.displayHeight!=200 && cfg.displayHeight!=400) ||
       !validDisplayScale(cfg.displayScale) ||
       (cfg.displayAspect!=MachineConfig::DisplayAspect::Crt &&
        cfg.displayAspect!=MachineConfig::DisplayAspect::Native) ||
       cfg.dipBootDrive>3 || cfg.dipSerialBaudSwitches>31 ||
       (cfg.dipSystemDisplayLines!=200 && cfg.dipSystemDisplayLines!=400))
        throw std::invalid_argument("invalid machine configuration field");
    const auto clock=[](std::uint64_t hz) {
        if(!hz || hz>1000000000ULL)throw std::invalid_argument("invalid CPU clock");
        return hz;
    };
    clock(cfg.main6809ClockHz);clock(cfg.main8088ClockHz);
    clock(cfg.z80ClockHz);clock(cfg.displayClockHz);
    (void)resolveDisplaySpeed(cfg.mainSpeed,cfg.displaySpeed,cfg.displaySpeedLimit);
    const auto speedText=[](int n){return n==MachineConfig::autoSpeed?std::string("auto"):std::to_string(n);};
    const auto validPath=[](const std::string& value) {
        if(value.find_first_of("\r\n#;")!=std::string::npos)
            throw std::invalid_argument("path contains INI delimiter or newline");
        // The INI parser trims whitespace; preserving a path with leading or
        // trailing whitespace would silently change its meaning on reload.
        if(!value.empty() && (std::isspace(static_cast<unsigned char>(value.front())) ||
                              std::isspace(static_cast<unsigned char>(value.back()))))
            throw std::invalid_argument("path has leading/trailing whitespace");
        return value;
    };
    for(const auto& name:{cfg.main6809Rom,cfg.main8088Rom,cfg.main8088OptionRom,cfg.displayRom,
                          cfg.ankRom,cfg.kanjiRom,cfg.kanji2Rom,cfg.serial0,cfg.romCardImage,cfg.cmtImage,cfg.printerOutput})
        validPath(name);
    if(cfg.cmtImage.empty() && cfg.cmtRecord)
        throw std::invalid_argument("cmt.mode=record requires cmt.image");
    for(const auto& path:cfg.floppy2d)validPath(path);
    for(const auto& path:cfg.floppy2hd)validPath(path);
    for(const auto& path:cfg.hddImages)validPath(path);
    for(const auto& path:cfg.bubbleImages)validPath(path);
    if(cfg.serial0!="pty" && cfg.serial0!="none" && cfg.serial0.rfind("/dev/",0)!=0)
        throw std::invalid_argument("serial0 must be pty, none or /dev/...");
    const auto boolean=[](bool enabled){return enabled?"true":"false";};
    std::ostringstream out;
    out<<"# FM-11 emulator user configuration\n"
       <<"[main_cpu]\nspeed = "<<cfg.mainSpeed
       <<"\nidle = "<<(cfg.mainIdleHint?"auto":"off")<<"\n\n"
       <<"[main_6809]\ninstalled = "<<boolean(cfg.main6809Installed)
       <<"\ncpu = "<<(cfg.main6809Cpu==CpuType::HD6309?"6309":"6809")
       <<"\nclock_hz = "<<cfg.main6809ClockHz
       <<"\nrom = "<<cfg.main6809Rom<<"\n\n"
       <<"[main_8088]\ninstalled = "<<boolean(cfg.main8088Installed)
       <<"\ncpu = "<<(cfg.main8088Cpu==CpuType::NECV20?"v20":"8088")
       <<"\nclock_hz = "<<cfg.main8088ClockHz
       <<"\nrom = "<<cfg.main8088Rom
       <<"\noption_rom = "<<cfg.main8088OptionRom<<"\n\n"
       <<"[optional_cpu]\ntype = "<<(cfg.z80Installed?"z80":"none")
       <<"\nclock_hz = "<<cfg.z80ClockHz<<"\n\n"
       <<"[display_cpu]\ncpu = "<<(cfg.displayCpu==CpuType::HD6309?"6309":"6809")
       <<"\nclock_hz = "<<cfg.displayClockHz
       <<"\nspeed = "<<speedText(cfg.displaySpeed)
       <<"\nspeed_limit = "<<speedText(cfg.displaySpeedLimit)
       <<"\nidle = "<<displayIdleName(cfg.displayIdle)
       <<"\nrom = "<<cfg.displayRom
       <<"\nank_rom = "<<cfg.ankRom
       <<"\nkanji_rom = "<<cfg.kanjiRom
       <<"\nkanji2_rom = "<<cfg.kanji2Rom<<"\n\n"
       <<"[memory]\nram_kib = "<<cfg.ramKiB<<"\n\n"
       <<"[display]\nheight = "<<cfg.displayHeight
       <<"\naspect = "<<(cfg.displayAspect==MachineConfig::DisplayAspect::Crt?"crt":"native")
       <<"\nscale = "<<displayScaleText(cfg.displayScale)<<"\n\n"
       <<"[DIPSW]\nmain_cpu = "<<(cfg.mainSelected==MachineConfig::MainSelection::Cpu6809?"6809":"8088")
       <<"\n2D_FDD = "<<boolean(cfg.boot2dFdd)
       <<"\n2HD_FDD = "<<boolean(cfg.boot2hdFdd)
       <<"\nHDD = "<<boolean(cfg.bootHdd)
       <<"\nboot_drive = "<<cfg.dipBootDrive
       <<"\nbubble = "<<boolean(cfg.dipBootBubble)
       <<"\nrom_boot = "<<boolean(cfg.dipBootRom)
       <<"\nserial_cd = "<<(cfg.dipSerialCd==MachineConfig::SerialCd::Ignore?"ignore":"cd_dsr")
       <<"\nserial_mode = "<<(cfg.dipSerialMode==MachineConfig::SerialMode::Async?"async":"sync")
       <<"\nserial_baud_sw4_8 = "<<cfg.dipSerialBaudSwitches
       <<"\ndisplay_lines = "<<cfg.dipSystemDisplayLines<<"\n\n"
       <<"[rom_card]\nimage = "<<cfg.romCardImage<<"\n\n[cmt]\nimage = "<<cfg.cmtImage
       <<"\nmode = "<<(cfg.cmtRecord?"record":cfg.cmtReadOnly?"play":"auto")<<"\n\n[floppy_2d]\n";
    for(unsigned i=0;i<4;++i)out<<"drive"<<i<<" = "<<cfg.floppy2d[i]<<"\n";
    out<<"\n[floppy_2hd]\n";
    for(unsigned i=0;i<4;++i)out<<"drive"<<i<<" = "<<cfg.floppy2hd[i]<<"\n";
    if(!std::isfinite(cfg.floppySpeed) || !std::isfinite(cfg.hddSpeed) ||
       cfg.floppySpeed<0.1 || cfg.floppySpeed>100 || cfg.hddSpeed<0.1 || cfg.hddSpeed>100)
        throw std::invalid_argument("disk speed must be 0.1..100");
    out<<std::setprecision(17)<<"\n[floppy]\ntiming = "<<(cfg.floppyTimed?"timed":"fast")
       <<"\nhardware_control = "<<(cfg.floppyHardwareControl?"true":"false")
       <<"\nspeed = "<<cfg.floppySpeed
       <<"\n\n[hdd]\n";
    for(unsigned i=0;i<4;++i)out<<"drive"<<i<<" = "<<cfg.hddImages[i]<<"\n";
    out<<"timing = "<<(cfg.hddTimed?"timed":"fast")
       <<"\nspeed = "<<cfg.hddSpeed
       <<"\n\n[serial]\nserial0 = "<<cfg.serial0
       <<"\nflow_control = "<<(cfg.serialRtsCts?"rtscts":"none")
       <<"\ntiming = "<<(cfg.serialClocked?"clocked":"immediate")<<"\n";
    out<<"\n[bubble]\n";
    for(unsigned i=0;i<4;++i)out<<"drive"<<i<<" = "<<cfg.bubbleImages[i]<<"\n";
    out<<"\n[printer]\noutput = "<<cfg.printerOutput<<"\n";
    out<<"\n[hardware]\nbubble = "<<(cfg.bubbleEnabled?"true":"false")
       <<"\ncmt = "<<(cfg.cmtEnabled?"true":"false")
       <<"\nprinter = "<<(cfg.printerEnabled?"true":"false")
       <<"\nlight_pen = "<<(cfg.lightPenEnabled?"true":"false")<<"\n";
    out<<"\n[frontend]\n";
    for(const auto& field:fontFields(cfg.frontendFonts))out<<field.first<<" = "<<field.second<<"\n";
    return out.str();
}

namespace {
void atomicConfigWrite(const std::string& destination,const std::string& contents) {
    if(destination.empty())throw std::runtime_error("HOME/XDG_CONFIG_HOME has no absolute path");
    const auto parent=std::filesystem::absolute(destination).parent_path();
    std::error_code ec;
    std::filesystem::create_directories(parent,ec);
    if(ec)throw std::runtime_error("cannot create user config directory: "+ec.message());
    // Do not follow a symlink at the destination; rename replaces the entry
    // itself. The temporary file must be in the same directory for atomicity.
    std::string pattern=destination+".tmp.XXXXXX";
    std::vector<char> temporary(pattern.begin(),pattern.end());
    temporary.push_back('\0');
    const int fd=::mkstemp(temporary.data());
    if(fd<0)throw std::runtime_error("cannot create config temp file: "+std::string(std::strerror(errno)));
    const std::string tmp=temporary.data();
    bool fdOpen=true;
    try {
        if(::fchmod(fd,0600)!=0)throw std::runtime_error("cannot chmod config");
        std::size_t offset=0;
        while(offset<contents.size()) {
            const auto written=::write(fd,contents.data()+offset,contents.size()-offset);
            if(written<0 && errno==EINTR)continue;
            if(written<=0)throw std::runtime_error("config write failed");
            offset+=static_cast<std::size_t>(written);
        }
        if(::fsync(fd)!=0)throw std::runtime_error("config fsync failed");
        const int closeResult=::close(fd);
        fdOpen=false;
        if(closeResult!=0)throw std::runtime_error("config close failed");
        if(::rename(tmp.c_str(),destination.c_str())!=0)
            throw std::runtime_error("config rename failed: "+std::string(std::strerror(errno)));
    } catch(...) {
        if(fdOpen)::close(fd);
        ::unlink(tmp.c_str());
        throw;
    }
}
}
void saveUserMachineConfig(const MachineConfig& config) {
    // The hardware editor may have been opened before a font-only Save.
    // Preserve the last persisted font preferences rather than overwriting
    // them with stale runtime state. A new file uses the supplied defaults.
    auto saved=config;
    const auto path=userMachineConfigPath();
    if(exists(path))saved.frontendFonts=parseMachineConfigFile(path).frontendFonts;
    atomicConfigWrite(path,serializeMachineConfig(saved));
}
namespace {
template<typename Fields>
void savePreferenceFields(const Fields& fields,const std::string& targetSection,
                          const std::string& explicitPath) {
    const auto destination=explicitPath.empty()?userMachineConfigPath():explicitPath;
    if(destination.empty())throw std::runtime_error("no writable user config path");
    std::string original;
    std::error_code ec;
    const bool present=std::filesystem::exists(destination,ec);
    if(ec)throw std::runtime_error("cannot inspect configuration: "+ec.message());
    const auto source=present?destination:explicitPath.empty() && exists("/etc/fm11emu.conf")?
        std::string("/etc/fm11emu.conf"):std::string{};
    if(!source.empty()) {
        std::ifstream in(source,std::ios::binary);
        if(!in)throw std::runtime_error("cannot read configuration: "+source);
        std::ostringstream data;
        data<<in.rdbuf();
        if(in.bad() || data.bad())throw std::runtime_error("cannot read configuration: "+source);
        original=data.str();
    } else if(!explicitPath.empty())throw std::runtime_error("explicit configuration no longer exists");
    // Preserve every non-font line, including comments, hardware settings
    // and unknown future frontend keys. Replace duplicate font keys too.
    std::istringstream in(original);
    std::ostringstream out;
    std::string line,section;
    bool inserted=false;
    auto insert=[&] {
        for(const auto& field:fields)out<<field.first<<" = "<<field.second<<"\n";
        inserted=true;
    };
    while(std::getline(in,line)) {
        auto logical=trim(line.substr(0,line.find_first_of("#;")));
        if(!logical.empty() && logical.front()=='[' && logical.back()==']') {
            if(section==targetSection && !inserted)insert();
            section=trim(logical.substr(1,logical.size()-2));
        } else if(section==targetSection) {
            const auto eq=logical.find('=');
            if(eq!=std::string::npos) {
                const auto key=trim(logical.substr(0,eq));
                if(std::any_of(fields.begin(),fields.end(),[&](const auto& item){return item.first==key;}))
                    continue;
            }
        }
        out<<line<<"\n";
    }
    if(!inserted) {
        if(section!=targetSection)out<<"\n["<<targetSection<<"]\n";
        insert();
    }
    atomicConfigWrite(destination,out.str());
}
}
void saveFrontendFonts(const FrontendFonts& fonts,const std::string& explicitPath) {
    savePreferenceFields(fontFields(fonts),"frontend",explicitPath);
}
void saveDisplayScale(double scale,const std::string& explicitPath) {
    const std::array<std::pair<std::string,std::string>,1> fields={{{"scale",displayScaleText(scale)}}};
    savePreferenceFields(fields,"display",explicitPath);
}
