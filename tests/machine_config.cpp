#include "MachineConfig.h"
#include "Machine.h"
#include "Main6809Board.h"
#include "Main8088Board.h"
#include "MainZ80Board.h"
#include <cstdio>
#include <fstream>
#include <memory>
#include <string>

int main() {
    const std::string path="fm11emu-config-regression.conf";
    {
        std::ofstream out(path);
        if(!out)return 1;
        out<<"[main_6809]\ninstalled = true\ncpu = 6309\nclock_hz = 3000000\nrom = test-6809.rom\n"
              "[main_8088]\ninstalled = true\ncpu = v20\nclock_hz = 8000000\nrom = test-8088.rom\n"
              "[DIPSW]\nmain_cpu = 8088\n2D_FDD = true\n2HD_FDD = false\nHDD = false\n"
              "[optional_cpu]\ntype = z80\nclock_hz = 4000000\n"
              "[display_cpu]\ncpu = 6309\nclock_hz = 2000000\nrom = test-display.rom\nank_rom = test-ank.rom\n"
              "[memory]\nram_kib = 384\n"
              "[display]\nheight = 200\naspect = native\n"
              "[floppy_2d]\ndrive0 = system.d88\ndrive3 = extra.d88\n"
              "[floppy_2hd]\ndrive1 = hd1.raw\ndrive2 = hd2.raw\n"
              "[hdd]\nimage = fixed-disk.img\ntiming = timed\n";
    }
    auto config=parseMachineConfigFile(path);
    if(!config.main6809Installed || !config.main8088Installed ||
       config.main6809Cpu!=CpuType::HD6309 ||
       config.main8088Cpu!=CpuType::NECV20 ||
       config.mainSelected!=MachineConfig::MainSelection::Cpu8088 ||
       !config.z80Installed || config.main6809ClockHz!=3000000 ||
       config.main8088ClockHz!=8000000 ||
       config.main6809Rom!="test-6809.rom" ||
       config.main8088Rom!="test-8088.rom" ||
       config.displayCpu!=CpuType::HD6309 ||
       config.displayRom!="test-display.rom" ||
       config.displayHeight!=200 ||
       config.displayAspect!=MachineConfig::DisplayAspect::Native ||
       config.ankRom!="test-ank.rom" ||
       config.floppy2d[0]!="system.d88" ||
       config.floppy2d[3]!="extra.d88" ||
       config.floppy2d[1]!="" ||
       config.floppy2hd[1]!="hd1.raw" ||
       config.floppy2hd[2]!="hd2.raw" ||
       config.ramKiB!=384 ||
       config.hddImages[0]!="fixed-disk.img" || !config.hddTimed ||
       !config.boot2dFdd || config.boot2hdFdd || config.bootHdd ||
       config.bootDip()!=0xdf)return 2;

    {std::ofstream out(path);out<<"[hdd]\nimage=old.img\ndrive1=one.img\ndrive3=three.img\n";}
    const auto disks=parseMachineConfigFile(path);
    if(disks.hddImages!=std::array<std::string,4>{"old.img","one.img","","three.img"})return 60;
    for(const char* invalid:{"drive4=bad.img","image=a.img\ndrive0=b.img","drive0=b.img\nimage=a.img"}) {
        {std::ofstream out(path);out<<"[hdd]\n"<<invalid<<"\n";}
        try {(void)parseMachineConfigFile(path);return 61;}
        catch(const std::runtime_error&) {}
    }
    // Original DIP default enables both FDD formats and disables HDD.
    MachineConfig defaults;
    if(!defaults.main6809Installed || !defaults.main8088Installed || !defaults.z80Installed ||
       defaults.main6809Rom!="builtin" || defaults.main8088Rom!="builtin" ||
       defaults.displayRom!="builtin" || defaults.ankRom!="builtin" ||
       defaults.kanjiRom!="builtin" || defaults.kanji2Rom!="builtin")return 90;
    if(defaults.mainSpeed!=0 || defaults.displaySpeed!=-1 || defaults.displaySpeedLimit!=-1)return 40;
    if(config.mainSpeed!=0 || config.displaySpeed!=-1 || config.displaySpeedLimit!=-1)return 41;
    if(defaults.hddTimed)return 24;
    if(!defaults.floppyHardwareControl || defaults.floppyTimed || !config.floppyHardwareControl)return 94;
    if(defaults.displayHeight!=400 || defaults.displayAspect!=MachineConfig::DisplayAspect::Crt)return 19;
    if(defaults.displayCpu!=CpuType::MC6809)return 29;
    if(defaults.ramKiB!=1024)return 23;
    if(defaults.bootDip()!=0x9f)return 10;
    // Verify all three independently controlled SW6..SW8 bits.
    defaults.boot2dFdd=false;
    defaults.boot2hdFdd=false;
    defaults.bootHdd=true;
    if(defaults.bootDip()!=0x7f)return 11;
    defaults.boot2dFdd=true;
    defaults.boot2hdFdd=true;
    if(defaults.bootDip()!=0x1f)return 12;

    Machine machine;
    if(machine.systemBoard().displayCpu().is6309Enabled())return 30;
    machine.setDisplayCpu6309Enabled(config.displayCpu==CpuType::HD6309);
    if(!machine.systemBoard().displayCpu().is6309Enabled())return 31;
    // Execute an HD6309-only opcode, LDE #$5A ($11 $86 $5A),
    // in the sub-CPU, not in the independent main CPU card.
    DisplaySubsystem::RomImage subRom{};
    subRom[0x1000]=0x11;
    subRom[0x1001]=0x86;
    subRom[0x1002]=0x5a;
    subRom[0x4ffe]=0xc0;
    subRom[0x4fff]=0x00;
    machine.loadDisplayRom(subRom);
    machine.reset();
    if(machine.displayCpuPc()!=0xc000 ||
       !machine.systemBoard().displayCpu().executeOne() ||
       machine.systemBoard().displayCpu().registers().e!=0x5a)return 36;
    machine.reset();
    if(!machine.systemBoard().displayCpu().is6309Enabled())return 32;
    machine.setDisplayCpu6309Enabled(false);
    if(machine.systemBoard().displayCpu().is6309Enabled())return 33;
    auto m6809=std::make_unique<Main6809Board>(config.main6809Cpu);
    m6809->setCpuClockHz(config.main6809ClockHz);
    auto* board6809=m6809.get();
    const auto a=machine.addBoard(std::move(m6809));
    const auto b=machine.addBoard(std::make_unique<Main8088Board>(config.main8088Cpu));
    const auto c=machine.addBoard(std::make_unique<MainZ80Board>());
    machine.set8088ClockHz(config.main8088ClockHz);
    machine.setZ80ClockHz(config.z80ClockHz);
    machine.setActiveBoard(b); // DIP-selected 8088/V20.
    machine.configureFd05Boards(b,c);
    machine.enableFd05Selection(true);
    machine.systemBoard().setBootDip(config.bootDip());
    machine.reset();
    BYTE dip=0;
    if(!machine.systemBoard().readIo(0xfd23,dip) || dip!=0xdf)return 13;
    if(machine.activeCpuType()!=CpuType::NECV20 || machine.boardCount()!=3)return 3;
    // FD05 selects Z80, not the otherwise installed 6809 card.
    board6809->writeCpu(0xfd05,0x01);
    if(machine.activeCpuType()!=CpuType::Z80)return 4;
    board6809->writeCpu(0xfd05,0x00);
    if(machine.activeCpuType()!=CpuType::NECV20)return 5;
    // DIP-selected 6809 uses the same hardware with no board removal.
    machine.configureFd05Boards(a,c);
    machine.reset();
    if(machine.activeCpuType()!=CpuType::HD6309)return 6;
    board6809->writeCpu(0xfd05,0x01);
    if(machine.activeCpuType()!=CpuType::Z80)return 7;
    board6809->writeCpu(0xfd05,0x00);
    if(machine.activeCpuType()!=CpuType::HD6309)return 8;
    std::remove(path.c_str());
    // A DIP-only configuration inherits the installed-card defaults.
    {
        std::ofstream out(path);
        out<<"[DIPSW]\nmain_cpu=8088\n";
    }
    const auto dipOnly=parseMachineConfigFile(path);
    if(!dipOnly.main8088Installed || !dipOnly.main6809Installed ||
       !dipOnly.z80Installed ||
       dipOnly.mainSelected!=MachineConfig::MainSelection::Cpu8088)return 91;
    // Explicitly reject a DIP selection of a card that is not fitted.
    for(const char* missing:{"6809","8088"}) {
        {
            std::ofstream out(path);
            out<<"[main_"<<missing<<"]\ninstalled=false\n"
               <<"[DIPSW]\nmain_cpu="<<missing<<"\n";
        }
        try {(void)parseMachineConfigFile(path);return 9;}
        catch(const std::runtime_error&) {}
    }
    std::remove(path.c_str());
    // Invalid boot switch values must be rejected rather than silently
    // producing an unintended DIP mask.
    {
        std::ofstream out(path);
        out<<"[DIPSW]\n2HD_FDD = yes\n";
    }
    try {(void)parseMachineConfigFile(path);return 14;}
    catch(const std::runtime_error&) {}
    {
        std::ofstream out(path);
        out<<"[DIPSW]\nUNKNOWN = true\n";
    }
    try {(void)parseMachineConfigFile(path);return 15;}
    catch(const std::runtime_error&) {}
    // Legacy sections remain supported for existing user config files.
    {
        std::ofstream out(path);
        out<<"[main]\nactive=6809\n[boot]\n2D_FDD=false\n2HD_FDD=false\nHDD=true\n";
    }
    const auto legacy=parseMachineConfigFile(path);
    if(legacy.mainSelected!=MachineConfig::MainSelection::Cpu6809 ||
       legacy.bootDip()!=0x7f)return 16;
    // Conflicting old and new names must be rejected regardless of order.
    {
        std::ofstream out(path);
        out<<"[main]\nactive=6809\n[DIPSW]\nmain_cpu=8088\n";
    }
    try {(void)parseMachineConfigFile(path);return 17;}
    catch(const std::runtime_error&) {}
    {
        std::ofstream out(path);
        out<<"[DIPSW]\nHDD=true\n[boot]\nHDD=false\n";
    }
    try {(void)parseMachineConfigFile(path);return 18;}
    catch(const std::runtime_error&) {}
    // The SDL viewport accepts only 200 or 400 scanlines.
    {
        std::ofstream out(path);
        out<<"[display]\nheight = 400\n";
    }
    if(parseMachineConfigFile(path).displayHeight!=400)return 20;
    {
        std::ofstream out(path);
        out<<"[display]\nheight = 300\n";
    }
    try {(void)parseMachineConfigFile(path);return 21;}
    catch(const std::runtime_error&) {}
    {
        std::ofstream out(path);
        out<<"[display]\nunknown = 200\n";
    }
    try {(void)parseMachineConfigFile(path);return 22;}
    catch(const std::runtime_error&) {}
    std::remove(path.c_str());
    // Valid installed capacities: exactly eight 128 KiB steps.
    for(unsigned kib=128;kib<=1024;kib+=128) {
        {
            std::ofstream out(path);
            out<<"[memory]\nram_kib="<<kib<<"\n";
        }
        if(parseMachineConfigFile(path).ramKiB!=kib)return 24;
    }
    for(const char* invalid:{"0","64","192","1152","-128","128k","abc",""}) {
        {
            std::ofstream out(path);
            out<<"[memory]\nram_kib="<<invalid<<"\n";
        }
        try {(void)parseMachineConfigFile(path);return 25;}
        catch(const std::runtime_error&) {}
    }
    {
        std::ofstream out(path);
        out<<"[memory]\nunknown=256\n";
    }
    try {(void)parseMachineConfigFile(path);return 26;}
    catch(const std::runtime_error&) {}
    // Disk timing is opt-in and independent of the user's configuration.
    for(const std::string timing:{"fast","timed"}) {
        {std::ofstream out(path);out<<"[floppy]\ntiming = "<<timing<<"\n";}
        const auto timingConfig=parseMachineConfigFile(path);
        if(timingConfig.floppyTimed!=(timing=="timed") || !timingConfig.floppyHardwareControl)return 27;
    }
    for(const char* value:{"true","false"}) {
        {std::ofstream out(path);out<<"[floppy]\nhardware_control = "<<value<<"\n";}
        if(parseMachineConfigFile(path).floppyHardwareControl!=(std::string(value)=="true"))return 90;
    }
    {std::ofstream out(path);out<<"[floppy]\nhardware_control = invalid\n";}
    try {(void)parseMachineConfigFile(path);return 91;}
    catch(const std::runtime_error&) {}
    {std::ofstream out(path);out<<"[floppy]\ntiming = strict\n";}
    try {(void)parseMachineConfigFile(path);return 28;}
    catch(const std::runtime_error&) {}
    std::remove(path.c_str());
    for(const char* value:{"6809","6309"}) {
        {std::ofstream out(path);out<<"[display_cpu]\ncpu="<<value<<"\n";}
        const auto parsed=parseMachineConfigFile(path);
        if(parsed.displayCpu!=(std::string(value)=="6309"?CpuType::HD6309:CpuType::MC6809))
            return 34;
    }
    {std::ofstream out(path);out<<"[display_cpu]\ncpu=6502\n";}
    try {(void)parseMachineConfigFile(path);return 35;}
    catch(const std::runtime_error&) {}
    std::remove(path.c_str());
    for(unsigned n=0;n<=20;++n) {
        {std::ofstream out(path);out<<"[main_cpu]\nspeed="<<n<<"\n[display_cpu]\nspeed="<<n<<"\nspeed_limit=auto\n";}
        const auto c=parseMachineConfigFile(path);
        if(c.mainSpeed!=n || c.displaySpeed!=int(n) || c.displaySpeedLimit!=-1)return 42;
    }
    for(const char* key:{"speed","speed_limit"})for(const char* bad:{"21","-1","1.5","0x10","abc",""}) {
        {std::ofstream out(path);out<<"[display_cpu]\n"<<key<<"="<<bad<<"\n";}
        try {(void)parseMachineConfigFile(path);return 43;}
        catch(const std::runtime_error&) {}
    }
    {std::ofstream out(path);out<<"[main_cpu]\nspeed=auto\n";}
    try {(void)parseMachineConfigFile(path);return 44;}
    catch(const std::runtime_error&) {}
    // Exhaust all 10,164 legal combinations; auto and explicit zero
    // limits must be identical and independent of ROM or idle mode.
    for(unsigned main=0;main<=20;++main)
        for(int speed=-1;speed<=20;++speed)
            for(int limit=-1;limit<=20;++limit) {
                const unsigned req=speed<0?main:unsigned(speed);
                const unsigned cap=limit<0?0u:unsigned(limit);
                const auto expected=!req?cap:!cap?req:(req<cap?req:cap);
                if(resolveDisplaySpeed(main,speed,limit)!=expected)return 45;
                if(limit<0 && resolveDisplaySpeed(main,speed,limit)!=
                              resolveDisplaySpeed(main,speed,0))return 46;
            }
    if(resolveDisplaySpeed(defaults.mainSpeed,defaults.displaySpeed,
                           defaults.displaySpeedLimit)!=0)return 47;
    // Old config files with no CPU-speed keys inherit unlimited defaults.
    {std::ofstream out(path);out<<"[display_cpu]\ncpu=6809\n";}
    const auto old=parseMachineConfigFile(path);
    if(resolveDisplaySpeed(old.mainSpeed,old.displaySpeed,old.displaySpeedLimit)!=0 ||
       old.displayIdle!=DisplayIdleDetector::Mode::Auto)return 48;
    if(parseDisplayIdle("heuristic")!=DisplayIdleDetector::Mode::Auto ||
       std::string(displayIdleName(parseDisplayIdle("heuristic")))!="auto")return 50;
    if(!old.mainIdleHint)return 91;
    {std::ofstream out(path);out<<"[main_cpu]\nidle=off\n";}
    if(parseMachineConfigFile(path).mainIdleHint)return 92;
    {std::ofstream out(path);out<<"[main_cpu]\nidle=heuristic\n";}
    try {(void)parseMachineConfigFile(path);return 93;}
    catch(const std::runtime_error&) {}
    // Explicit limits still cap unlimited and finite requests.
    if(resolveDisplaySpeed(0,-1,4)!=4 ||
       resolveDisplaySpeed(20,-1,7)!=7 ||
       resolveDisplaySpeed(20,3,7)!=3)return 49;
    std::remove(path.c_str());
    return 0;
}
