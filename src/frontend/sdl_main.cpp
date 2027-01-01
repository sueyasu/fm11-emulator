#include "Machine.h"
#include "ThreadName.h"
#include "DebugMonitor.h"
#include "SdlCpuPacer.h"
#include "OpenGlRenderer.h"
#include "DisplayFrameGate.h"
#include "DisplayGeometry.h"
#include "LightPenInput.h"
#include "FrontendWait.h"
#include "CpuSpeedMeter.h"
#include "Main6809Board.h"
#include "MainZ80Board.h"
#include "Main8088Board.h"
#include "MachineConfig.h"
#include "InstalledResources.h"
#ifdef FM11_SETTINGS_GUI
#include "SettingsGui.h"
#include "MainMenuGui.h"
#include "I18n.h"
#include "GuiMessages.h"
#endif
#include "SerialBackend.h"
#include "DisplayBitmap.h"
#include "KanjiTestPattern.h"
#include "RomFiles.h"
#include "HostImageSync.h"
#include "LiveFloppyMounts.h"
#include "SdlBeeper.h"
#include "SdlGuestKeyboard.h"
#include <SDL.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <csignal>
#include <iomanip>
#include <memory>
#include <new>
#include <cerrno>
#include <cstdlib>
#include <fcntl.h>
#include <termios.h>
#include <unistd.h>
#include <sys/stat.h>
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <iostream>
#include <sstream>
#include <fstream>
#include <iterator>
#include <vector>
#include <stdexcept>
#include <string>
#include <mutex>
#include <atomic>
#include <thread>
#include <poll.h>
#include <deque>

namespace {
template<class F> struct OnScopeExit {
    F action;
    ~OnScopeExit() noexcept {action();}
};
template<class F> OnScopeExit(F)->OnScopeExit<F>;
volatile std::sig_atomic_t headlessStopRequested=0;
void requestHeadlessStop(int) {headlessStopRequested=1;}
// Poll stdin without blocking SDL shutdown while no line is entered.
class MonitorInput {
public:
    MonitorInput():thread_([this]{
        (void)setCurrentThreadName("fm11-monitor");
        readLoop();
    }) {}
    ~MonitorInput() {stop_=true;if(thread_.joinable())thread_.join();}
    bool pop(std::string& line) {
        std::lock_guard<std::mutex> lock(mutex_);
        if(queue_.empty())return false;
        line=std::move(queue_.front());queue_.pop_front();return true;
    }
private:
    void readLoop() {
        std::string partial;
        while(!stop_) {
            pollfd fd{STDIN_FILENO,POLLIN|POLLHUP,0};
            const int ready=::poll(&fd,1,100);
            if(ready<0) {if(errno==EINTR)continue;return;}
            if(ready==0)continue;
            if(!(fd.revents&(POLLIN|POLLHUP)))return;
            char buf[256];
            const ssize_t n=::read(STDIN_FILENO,buf,sizeof(buf));
            if(n<=0)return;
            for(ssize_t i=0;i<n;++i) {
                if(buf[i]=='\n') {
                    if(!partial.empty() && partial.back()=='\r')partial.pop_back();
                    {std::lock_guard<std::mutex> lock(mutex_);queue_.push_back(std::move(partial));}
                    partial.clear();
                } else if(partial.size()<4096)partial+=buf[i];
            }
        }
    }
    std::atomic<bool> stop_{false};
    std::mutex mutex_;
    std::deque<std::string> queue_;
    std::thread thread_; // start only after every accessed member exists
};
struct Sdl {
    Sdl() {
        if(SDL_Init(SDL_INIT_VIDEO|SDL_INIT_EVENTS)!=0)
            throw std::runtime_error(SDL_GetError());
    }
    ~Sdl(){SDL_Quit();}
};
struct Window {
    SDL_Window* window=nullptr;
    SDL_Renderer* renderer=nullptr;
    SDL_Texture* texture=nullptr;
    SDL_GLContext glContext=nullptr;
    double aspect=0;
    int menuHeight=0;
    double scale=1.0;
    double maxScale() const {
        SDL_Rect bounds{};
        const int display=SDL_GetWindowDisplayIndex(window);
        if(display<0 || SDL_GetDisplayUsableBounds(display,&bounds)!=0)
            return MachineConfig::maxDisplayScale;
        int top=0,left=0,bottom=0,right=0;
        SDL_GetWindowBordersSize(window,&top,&left,&bottom,&right);
        const int w=bounds.w-left-right-2*displayBorder;
        const int h=bounds.h-top-bottom-menuHeight-2*displayBorder;
        const double baseH=aspect>0?640/aspect:400;
        return std::min({MachineConfig::maxDisplayScale,w/640.0,h/baseH});
    }
    void resizeForAspect() {
        const double limit=maxScale();
        const double effective=std::max(MachineConfig::minDisplayScale,std::min(scale,limit));
        const auto g=scaledDisplayGeometry(aspect,effective);
        SDL_SetWindowSize(window,g.w+2*displayBorder,g.h+2*displayBorder+menuHeight);
    }
    std::unique_ptr<OpenGlRenderer> glRenderer;
    ~Window() {
        // GL resources must be destroyed while their context is current.
        glRenderer.reset();
        if(texture)SDL_DestroyTexture(texture);
        if(renderer)SDL_DestroyRenderer(renderer);
        if(glContext)SDL_GL_DeleteContext(glContext);
        if(window)SDL_DestroyWindow(window);
    }
    void setMode(bool high) {
        const int height=high?400:200;
        if(renderer) {
            if(texture)SDL_DestroyTexture(texture);
            texture=SDL_CreateTexture(renderer,SDL_PIXELFORMAT_ARGB8888,
                                       SDL_TEXTUREACCESS_STREAMING,640,height);
            if(!texture)throw std::runtime_error(SDL_GetError());
        }
        resizeForAspect();
    }
};
std::vector<BYTE> readDiskImage(const std::string& path) {
    std::ifstream file(path,std::ios::binary);
    if(!file)throw std::runtime_error("cannot open disk image: "+path);
    std::vector<BYTE> bytes(std::istreambuf_iterator<char>{file},
                            std::istreambuf_iterator<char>{});
    if(file.bad())throw std::runtime_error("cannot finish reading disk image: "+path);
    return bytes;
}
// Preserve D88 sector headers and commit the whole image atomically.
// Never truncate the mounted file before every byte of the replacement
// has reached a temporary file in the same directory.
std::uint64_t parseCount(const std::string& text) {
    std::size_t end=0;
    const auto value=std::stoull(text,&end,0);
    if(end!=text.size())throw std::invalid_argument("invalid cycle limit");
    return value;
}
void usage() {
    std::cout<<"usage: fm11-sdl [--no-gui] [--run-for-ms N] [--rom FILE] [--6809-rom FILE] [--high] [--cycles N] [--test-kanji] [--main-rom FILE] [--ank-rom FILE] [--kanji-rom FILE] [--kanji2-rom FILE] [--test-kanji-level 1|2] [--floppy-2d FILE | --floppy-2hd FILE] [--floppy-drive 0..3] [--boot-dip VALUE] [--config FILE] [--8088-rom FILE] [--cpu-speed] [--display-idle off|auto] [--speed 0..20] [--display-speed auto|0..20] [--display-speed-limit auto|0..20] [--renderer auto|gl|software] [--scanlines] [--aspect W:H] [--aspect-4-3] [--monitor] [--breakpoint ADDR]...\n"
             <<"  Floppy options accept RAW or D88 (format detected by image size/content).\n"
             <<"  ROM defaults to builtin (compatible firmware); explicit ROM paths may be set in the config file\n"
             <<"  Initial window height: [display].height=200|400 (default 400); --high forces 400\n"
             <<"  File / Settings / Help in CRT menu; Ctrl+Shift+F10 settings; Ctrl+Shift+F2 pause; Ctrl+Shift+F12 quit\n"
             <<"  --no-gui: run CPU, display CPU, PTM, disks and serial without initializing SDL.\n"
             <<"            Use --monitor to control the guest through stdin. Ctrl+C/SIGTERM exits cleanly.\n"
             <<"  --breakpoint ADDR: initial CPU hex breakpoint; repeatable, implies --monitor.\n"
             <<"  --run-for-ms N: exit headless mode after N milliseconds (integration testing).\n"
             <<"  --test-kanji: ROM glyph gallery, PgUp/PgDn change page (40x25 glyphs).\n"
             <<"                Uses --kanji-rom FILE or the configured ROM (default: builtin).\n"
             <<"                F3 switches level 1/2 when --kanji2-rom is loaded.\n"
             <<"  --kanji2-rom FILE: optional JIS level-2 128-KiB ROM.\n"
             <<"  --test-kanji-level 1|2: initial gallery ROM bank.\n"
             <<"  --speed N: main CPU multiplier (default 0=unlimited, 1=real-time).\n"
             <<"  --display-idle off|auto: default auto (compatible ROM ACK polling hint).\n"
             <<"  --display-speed N|auto: sub-CPU multiplier (default auto=main speed).\n"
             <<"  --display-speed-limit N|auto: upper multiplier (default auto: no ceiling; same as 0).\n"
             <<"             0 means unlimited; PTM/NMI and disk clocks are independent.\n"
             <<"  --renderer auto (default): prefer OpenGL 3.3, fall back to software.\n"
             <<"  --aspect W:H: override the display aspect ratio for this run.\n"
             <<"  --aspect-4-3: alias for --aspect 4:3.\n"
             <<"  200-line display uses 2x vertical pixels; --scanlines adds CRT-style dark rows.\n"
             <<"  Mode is user-selected until hardware mode bits are decoded.\n";
}
}
int main(int argc,char** argv) {
    try {
        std::string displayRomOverride, mainRomPath, main6809RomOverride, ankPath, kanjiPath, kanji2Path, floppyPath;
        std::string configPath,main8088RomOverride;
        int mainSpeedOverride=-2,displaySpeedOverride=-2,displayLimitOverride=-2;
        std::string rendererMode="auto";
        bool scanlines=false;
        double aspectOverride=0;
        bool noGui=false;
        std::uint64_t runForMs=0;
        bool testKanji=false;
        unsigned kanjiPage=0;
        unsigned kanjiLevel=1;
        unsigned floppyDrive=0, floppyChannel=0;
        unsigned bootDip=0x9f;
        bool bootDipOverridden=false;
        bool high=false, highOverridden=false, cpuSpeed=false, monitorEnabled=false;
        std::string displayIdleOverride;
        std::vector<std::string> startupBreakpoints;
        std::uint64_t instructions=10000;
        for(int i=1;i<argc;++i) {
            const std::string arg=argv[i];
            if(arg=="--help"){usage();return 0;}
            if(arg=="--no-gui"){noGui=true;continue;}
            if(arg=="--high"){high=true;highOverridden=true;continue;}
            if(arg=="--scanlines"){scanlines=true;continue;}
            if(arg=="--aspect-4-3"){aspectOverride=4.0/3.0;continue;}
            if(arg=="--aspect") {
                if(i+1>=argc)throw std::invalid_argument("--aspect requires W:H");
                const std::string ratio=argv[++i];
                const auto colon=ratio.find(':');
                if(colon==std::string::npos)
                    throw std::invalid_argument("--aspect requires W:H");
                const auto parsePart=[](const std::string& part) {
                    std::size_t end=0;
                    const double value=std::stod(part,&end);
                    if(end!=part.size() || !std::isfinite(value) || value<=0)
                        throw std::invalid_argument("--aspect requires positive finite W:H");
                    return value;
                };
                aspectOverride=parsePart(ratio.substr(0,colon))/parsePart(ratio.substr(colon+1));
                if(!std::isfinite(aspectOverride) || aspectOverride<0.25 || aspectOverride>4)
                    throw std::invalid_argument("--aspect ratio must be between 1:4 and 4:1");
                continue;
            }
            if(arg=="--test-kanji"){testKanji=true;continue;}
            if(arg=="--cpu-speed"){cpuSpeed=true;continue;}
            if(arg=="--monitor"){monitorEnabled=true;continue;}
            if(arg=="--breakpoint") {
                if(i+1>=argc)throw std::invalid_argument("--breakpoint requires an address");
                startupBreakpoints.emplace_back(argv[++i]);
                monitorEnabled=true;
                continue;
            }
            if((arg=="--rom" || arg=="--cycles" || arg=="--main-rom" || arg=="--6809-rom" || arg=="--ank-rom" || arg=="--kanji-rom" || arg=="--kanji2-rom" || arg=="--test-kanji-level" || arg=="--floppy-2d" || arg=="--floppy-2hd" || arg=="--floppy-drive" || arg=="--boot-dip" || arg=="--config" || arg=="--8088-rom" || arg=="--speed" || arg=="--display-speed" || arg=="--display-speed-limit" || arg=="--display-idle" || arg=="--renderer" || arg=="--run-for-ms") && i+1<argc) {
                if(arg=="--run-for-ms")runForMs=parseCount(argv[++i]);
                else if(arg=="--rom")displayRomOverride=argv[++i];
                else if(arg=="--config")configPath=argv[++i];
                else if(arg=="--8088-rom")main8088RomOverride=argv[++i];
                else if(arg=="--6809-rom")main6809RomOverride=argv[++i];
                else if(arg=="--renderer") {
                    rendererMode=argv[++i];
                    if(rendererMode!="auto" && rendererMode!="gl" &&
                       rendererMode!="software")
                        throw std::invalid_argument("--renderer must be auto, gl, or software");
                }
                else if(arg=="--speed")mainSpeedOverride=parseCpuSpeed(argv[++i],false);
                else if(arg=="--display-speed")displaySpeedOverride=parseCpuSpeed(argv[++i],true);
                else if(arg=="--display-speed-limit")displayLimitOverride=parseCpuSpeed(argv[++i],true);
                else if(arg=="--display-idle") {displayIdleOverride=argv[++i];(void)parseDisplayIdle(displayIdleOverride);}
                else if(arg=="--main-rom")mainRomPath=argv[++i];
                else if(arg=="--ank-rom")ankPath=argv[++i];
                else if(arg=="--kanji-rom")kanjiPath=argv[++i];
                else if(arg=="--kanji2-rom")kanji2Path=argv[++i];
                else if(arg=="--test-kanji-level") {
                    const auto level=parseCount(argv[++i]);
                    if(level!=1 && level!=2)
                        throw std::invalid_argument("--test-kanji-level must be 1 or 2");
                    kanjiLevel=static_cast<unsigned>(level);
                }
                else if(arg=="--boot-dip") {
                    const auto v=parseCount(argv[++i]);
                    if(v>255)throw std::invalid_argument("--boot-dip must be a byte");
                    bootDip=static_cast<unsigned>(v);
                    bootDipOverridden=true;
                }
                else if(arg=="--floppy-drive") {
                    const auto d=parseCount(argv[++i]);
                    if(d>3)throw std::invalid_argument("--floppy-drive must be 0..3");
                    floppyDrive=static_cast<unsigned>(d);
                }
                else if(arg=="--floppy-2d" || arg=="--floppy-2hd") {
                    if(!floppyPath.empty())throw std::invalid_argument("only one floppy image may be mounted");
                    floppyChannel=arg=="--floppy-2hd"?1:0;
                    floppyPath=argv[++i];
                }
                else instructions=parseCount(argv[++i]);
            } else {usage();return 2;}
        }
        if(aspectOverride>0 && noGui)
            throw std::invalid_argument("--aspect requires a GUI");
        MachineConfig config=loadMachineConfig(configPath);
        const auto configuredAspect=[&] {
            return aspectOverride>0?aspectOverride:
                config.displayAspect==MachineConfig::DisplayAspect::Crt?10.0/7.0:0.0;
        };
        if(mainSpeedOverride!=-2)config.mainSpeed=unsigned(mainSpeedOverride);
        if(displaySpeedOverride!=-2)config.displaySpeed=displaySpeedOverride;
        if(displayLimitOverride!=-2)config.displaySpeedLimit=displayLimitOverride;
        if(!displayIdleOverride.empty())config.displayIdle=parseDisplayIdle(displayIdleOverride);
        if(!highOverridden)high=config.displayHeight==400;
        if(testKanji)high=true; // 16x16 glyphs at native 640x400, no vertical doubling
        // Explicit raw DIP override remains available.
        if(!bootDipOverridden)bootDip=config.bootDip();
        // Card-specific settings provide defaults. CLI --6809-rom/--8088-rom
        // override those defaults; --main-rom is the boot-ROM override for
        // the DIP-selected main card regardless of its architecture.
        std::string romPath=displayRomOverride.empty()?config.displayRom:displayRomOverride;
        std::string rom6809=main6809RomOverride.empty()?config.main6809Rom:main6809RomOverride;
        std::string rom8088=main8088RomOverride.empty()?config.main8088Rom:main8088RomOverride;
        if(!mainRomPath.empty()) {
            if(config.mainSelected==MachineConfig::MainSelection::Cpu6809)
                rom6809=mainRomPath;
            else rom8088=mainRomPath;
        }
        if(ankPath.empty())ankPath=config.ankRom;
        if(kanjiPath.empty())kanjiPath=config.kanjiRom;
        if(kanji2Path.empty())kanji2Path=config.kanji2Rom;
        if(testKanji &&
           (!mainRomPath.empty() || !main6809RomOverride.empty() || !main8088RomOverride.empty()))
            throw std::invalid_argument("CPU ROMs cannot be combined with display test modes");
        if(testKanji && kanjiPath.empty())
            kanjiPath=fm11::bundledRom;
        if(instructions>1000000)
            throw std::invalid_argument("--cycles must be <= 1000000");
        // Declare before Machine: CPU callbacks must be destroyed before
        // mounted host image descriptors and their sync worker.
        HostImageSync imageSync;
        auto machine=std::make_unique<Machine>();
        std::shared_ptr<LiveFloppyMounts> liveFloppies;
        Main6809Board* mainBoard=nullptr;
        bool z80Enabled=false;
        bool main8088Enabled=false;
        auto configureMachine=[&](bool startup) {
            mainBoard=nullptr;
            z80Enabled=false;
            main8088Enabled=false;
            liveFloppies.reset();
        machine->setDisplayCpu6309Enabled(config.displayCpu==CpuType::HD6309);
        machine->systemBoard().hddDevice()->enableTiming(config.hddTimed);
        if(!testKanji) {
            machine->loadDisplayRomFile(fm11::resolveRom(romPath,config.displayCpu==CpuType::HD6309?"display6309.bin":"display6809.bin"));
            if(!ankPath.empty())machine->loadAnkRomFile(fm11::resolveRom(ankPath,"ank.bin"));
            if(!kanjiPath.empty())machine->loadKanjiRomFile(fm11::resolveRom(kanjiPath,"kanji.bin"));
            if(!kanji2Path.empty())machine->loadKanji2RomFile(fm11::resolveRom(kanji2Path,"kanji2.bin"));
            if(!rom6809.empty() || !rom8088.empty()) {
                std::size_t cpu6809Index=0,cpu8088Index=0,z80Index=0;
                if(config.main6809Installed) {
                    auto mainCpu=std::make_unique<Main6809Board>(config.main6809Cpu);
                    if(!rom6809.empty())mainCpu->loadBootRomFile(fm11::resolveRom(rom6809,"boot6809.bin"));
                    else if(config.mainSelected==MachineConfig::MainSelection::Cpu6809)
                        throw std::invalid_argument("selected 6809 card requires [main_6809].rom or --main-rom/--6809-rom");
                    mainBoard=mainCpu.get();
                    mainCpu->setCpuClockHz(config.main6809ClockHz);
                    cpu6809Index=machine->addBoard(std::move(mainCpu));
                }
                machine->setRamKiB(config.ramKiB);
                if(config.main8088Installed) {
                    auto mainCpu=std::make_unique<Main8088Board>(config.main8088Cpu);
                    if(!rom8088.empty())mainCpu->bus().loadBootRomFile(fm11::resolveRom(rom8088,"boot8088.bin"));
                    else if(config.mainSelected==MachineConfig::MainSelection::Cpu8088)
                        throw std::invalid_argument("selected 8088 card requires [main_8088].rom or --main-rom/--8088-rom");
                    if(!config.main8088OptionRom.empty()) {
                        mainCpu->bus().loadOptionRomFile(config.main8088OptionRom);
                        std::cerr<<"Installed 8088 option ROM: "<<config.main8088OptionRom<<"\n";
                    }
                    cpu8088Index=machine->addBoard(std::move(mainCpu));
                    machine->set8088ClockHz(config.main8088ClockHz);
                    main8088Enabled=true;
                }
                const auto selectedIndex=config.mainSelected==MachineConfig::MainSelection::Cpu6809
                    ?cpu6809Index:cpu8088Index;
                // DIP selects the active main card even if both are fitted.
                // Only the optional Z80 is under FD05 arbitration.
                machine->setActiveBoard(selectedIndex);
                if(config.z80Installed) {
                    auto z80=std::make_unique<MainZ80Board>();
                    z80Index=machine->addBoard(std::move(z80));
                    machine->setZ80ClockHz(config.z80ClockHz);
                    machine->configureFd05Boards(selectedIndex,z80Index);
                    machine->enableFd05Selection(true);
                    z80Enabled=true;
                }
                // addBoard() attaches the CPU to the machine's shared
                // FloppyDevice. Mount only afterwards: mounting on the
                // CPU's initial private device would lose the image.
                {
                    auto floppy=machine->systemBoard().floppyDevice();
                    auto paths2d=config.floppy2d, paths2hd=config.floppy2hd;
                    if(!floppyPath.empty()) {
                        // CLI overrides the selected controller and physical drive.
                        (floppyChannel?paths2hd:paths2d)[floppyDrive]=floppyPath;
                    }
                    if(!config.romCardImage.empty()) {
                        if(std::any_of(paths2d.begin(),paths2d.end(),[](const auto& path){return !path.empty();}))
                            throw std::invalid_argument("ROM card and 2D FDD share a slot; eject all 2D media first");
                        machine->systemBoard().romBootCard().loadFile(config.romCardImage);
                        std::cerr<<"Mounted ROM card: "<<config.romCardImage<<"\n";
                    }
                    liveFloppies=std::make_shared<LiveFloppyMounts>(floppy,imageSync);
                    liveFloppies->installWriters();
                    for(unsigned channel=0;channel<2;++channel) {
                        const auto& paths=channel?paths2hd:paths2d;
                        for(unsigned drive=0;drive<4;++drive) {
                            if(paths[drive].empty())continue;
                            try {
                                liveFloppies->exchange(channel,drive,paths[drive]);
                            } catch(const std::exception& e) {
                                if(!startup)throw;
                                std::cerr<<"Warning: ejecting "<<(channel?"2HD":"2D")
                                         <<" FDD"<<drive<<": "<<paths[drive]
                                         <<" ("<<e.what()<<")\n";
                                (channel?config.floppy2hd:config.floppy2d)[drive].clear();
                                if(channel==floppyChannel && drive==floppyDrive)
                                    floppyPath.clear();
                                imageSync.pruneUnreferencedImages();
                                continue;
                            }
                            std::cerr<<"Mounted "<<(channel?"2HD":"2D")
                                     <<" FDD"<<drive<<": "<<paths[drive]<<"\n";
                        }
                    }
                }
                for(unsigned drive=0;drive<config.hddImages.size();++drive) {
                    auto& path=config.hddImages[drive];
                    if(path.empty())continue;
                    auto hdd=machine->systemBoard().hddDevice();
                    std::shared_ptr<HostImageSync::Image> ownedImage;
                    try {
                        const auto image=readDiskImage(path);
                        // Open the writable backing file before installing
                        // the medium, so an open failure leaves HDD absent.
                        ownedImage=imageSync.open(path);
                        MdcHddDevice::HostWrite writer=[ownedImage](std::size_t offset,
                                                   const BYTE* data,std::size_t length) {
                            return ownedImage->write(offset,data,length);
                        };
                        hdd->load(image,drive);
                        hdd->setHostWriter(std::move(writer),drive);
                    } catch(const std::exception& e) {
                        imageSync.unregisterImage(ownedImage);
                        if(!startup)throw;
                        std::cerr<<"Warning: ejecting MDC HDD"<<drive<<": "<<path
                                 <<" ("<<e.what()<<")\n";
                        path.clear();
                    }
                    if(!path.empty())
                        std::cerr<<"Mounted MDC HDD"<<drive<<": "<<path<<"\n";
                }
            }
        }
        // FD23 boot-device DIP is on the shared system board. An FM-11 BS
        // has no 6809 main CPU card, but its 8088 boot ROM still reads FD23.
        machine->systemBoard().setBootDip(static_cast<BYTE>(bootDip));
        if(mainBoard)mainBoard->setBootDip(static_cast<BYTE>(bootDip));

        machine->setDisplayCpuClockHz(testKanji?0:config.displayClockHz);
        const auto subSpeed=resolveDisplaySpeed(config.mainSpeed,config.displaySpeed,
            config.displaySpeedLimit);
        machine->setDisplayCpuSpeedMultiplier(subSpeed,0);
        machine->setDisplayIdleMode(config.displayIdle);
        machine->setMainIdleHintEnabled(config.mainIdleHint);
        machine->reset();
        if(!testKanji && config.bubbleEnabled)for(unsigned slot=0;slot<config.bubbleImages.size();++slot) {
            auto& path=config.bubbleImages[slot];
            if(path.empty())continue;
            try {
                machine->systemBoard().bubbleDevice().mount(slot,path);
                std::cerr<<"Mounted bubble "<<slot<<": "<<path<<"\n";
            } catch(const std::exception& e) {
                if(!startup)throw;
                std::cerr<<"Warning: ejecting bubble "<<slot<<": "<<path<<" ("<<e.what()<<")\n";
                path.clear();
            }
        }
        if(!testKanji && config.printerEnabled && !config.printerOutput.empty()) {
            machine->systemBoard().attachPrinter(config.printerOutput);
            std::cerr<<"Attached printer output: "<<config.printerOutput<<"\n";
        }
        if(!testKanji && config.cmtEnabled && !config.cmtImage.empty()) {
            machine->systemBoard().mountCassette(config.cmtImage,
                config.cmtReadOnly?CassetteDevice::Mode::Play:CassetteDevice::Mode::Auto);
            if(config.cmtRecord)machine->systemBoard().seekCassetteEnd();
            std::cerr<<"Mounted CMT: "<<config.cmtImage<<"\n";
        }
        if(testKanji) {
            machine->loadKanjiRomFile(fm11::resolveRom(kanjiPath,"kanji.bin"));
            if(!kanji2Path.empty())machine->loadKanji2RomFile(fm11::resolveRom(kanji2Path,"kanji2.bin"));
            KanjiTestPattern::paint(machine->systemBoard().displaySubsystem(),
                                    kanjiPage,kanjiLevel);
            std::cout<<"Kanji ROM gallery: "<<kanjiPath
                     <<(kanji2Path.empty()?"":" + "+kanji2Path)
                     <<" level="<<kanjiLevel
                     <<" ("<<KanjiTestPattern::glyphCount<<" glyphs, "
                     <<KanjiTestPattern::pages<<" pages)\n"
                     <<"PageUp/PageDown: change ROM range; F3: switch ROM level; Ctrl+Shift+F12: quit\n"
                     <<std::flush;
        }
        machine->systemBoard().usartDevice()->requireCarrierAndDsr(
            config.dipSerialCd==MachineConfig::SerialCd::CdAndDsr);
        machine->systemBoard().floppyDevice()->enableHardwareControl(config.floppyHardwareControl);
        machine->systemBoard().floppyDevice()->enableSeekTiming(config.floppyTimed);
        const bool physicalSerial=config.serial0!="pty" && config.serial0!="none";
        // Physical RX is already clocked by the host UART. Guest TX must
        // still be paced at the wire rate so remote XOFF can stop output.
        if(config.serialClocked || physicalSerial) {
            if(config.dipSerialMode!=MachineConfig::SerialMode::Async)
                throw std::invalid_argument(
                    "serial.timing=clocked requires DIP async mode");
            const auto clock=Fm11SerialClock::asyncClockHz(
                config.dipSerialBaudSwitches);
            if(!clock)throw std::invalid_argument(
                "serial.timing=clocked requires a defined DIP baud rate");
            machine->systemBoard().usartDevice()->setExternalClockHz(clock,physicalSerial);
        }
        };
        if(!noGui && runForMs)
            throw std::invalid_argument("--run-for-ms requires --no-gui");
        if(noGui && testKanji)
            throw std::invalid_argument("--test-kanji requires a GUI");
        configureMachine(true);
        // Headless mode does not initialize SDL video, events or audio.
        std::unique_ptr<Sdl> sdl;
        if(!noGui)sdl=std::make_unique<Sdl>();
        Window ui;
        ui.aspect=configuredAspect();
        ui.scale=config.displayScale;
        auto createWindow=[&](Uint32 flags) {
            // Keep the window unmapped while the renderer, monitor limits
            // and font-dependent menu height determine its final size.
            // In particular, a failed OpenGL attempt must never flash on screen.
            const auto g=scaledDisplayGeometry(ui.aspect,ui.scale);
            return SDL_CreateWindow("FM-11 Emulator",
                 SDL_WINDOWPOS_CENTERED,SDL_WINDOWPOS_CENTERED,
                 g.w+2*displayBorder,g.h+2*displayBorder,flags|SDL_WINDOW_HIDDEN);
        };
        if(!noGui && rendererMode!="software") {
            SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION,3);
            SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION,3);
            SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,SDL_GL_CONTEXT_PROFILE_CORE);
            ui.window=createWindow(SDL_WINDOW_OPENGL);
            if(ui.window) {
                ui.glContext=SDL_GL_CreateContext(ui.window);
                if(ui.glContext) {
                    try {
                        SDL_GL_SetSwapInterval(0); // never throttle CPU on VSYNC
                        ui.glRenderer=std::make_unique<OpenGlRenderer>();
                    } catch(const std::exception& e) {
                        if(rendererMode=="gl")throw;
                        std::cerr<<"OpenGL unavailable: "<<e.what()<<"; using software renderer\n";
                    }
                }
            }
            if(!ui.glRenderer) {
                if(rendererMode=="gl")
                    throw std::runtime_error(std::string("OpenGL unavailable: ")+SDL_GetError());
                if(ui.glContext) {SDL_GL_DeleteContext(ui.glContext);ui.glContext=nullptr;}
                if(ui.window) {SDL_DestroyWindow(ui.window);ui.window=nullptr;}
            }
        }
        if(!noGui && !ui.glRenderer) {
            ui.window=createWindow(0);
            if(!ui.window)throw std::runtime_error(SDL_GetError());
            ui.renderer=SDL_CreateRenderer(ui.window,-1,SDL_RENDERER_ACCELERATED);
            if(!ui.renderer)
                ui.renderer=SDL_CreateRenderer(ui.window,-1,SDL_RENDERER_SOFTWARE);
            if(!ui.renderer)throw std::runtime_error(SDL_GetError());
        }
        if(!noGui) {
            SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY,"0");
            ui.setMode(high);
        }
#ifdef FM11_SETTINGS_GUI
        // Separate SDL2 renderer: the emulated CRT's GL/software backend and
        // guest framebuffer are unaffected by the editor window.
        MachineConfig effectiveConfig=config;
        effectiveConfig.main6809Rom=rom6809;
        effectiveConfig.main8088Rom=rom8088;
        effectiveConfig.displayRom=romPath;
        effectiveConfig.ankRom=ankPath;
        effectiveConfig.kanjiRom=kanjiPath;
        effectiveConfig.kanji2Rom=kanji2Path;
        effectiveConfig.displayHeight=high?400:200;
        if(!floppyPath.empty())
            (floppyChannel?effectiveConfig.floppy2hd:effectiveConfig.floppy2d)[floppyDrive]=floppyPath;
        if(bootDipOverridden) {
            effectiveConfig.dipBootDrive=(~bootDip)&3u;
            effectiveConfig.dipBootRom=(bootDip&0x08)==0;
            effectiveConfig.dipBootBubble=(bootDip&0x10)==0;
            effectiveConfig.boot2dFdd=(bootDip&0x20)==0;
            effectiveConfig.boot2hdFdd=(bootDip&0x40)==0;
            effectiveConfig.bootHdd=(bootDip&0x80)==0;
        }
        std::unique_ptr<SettingsGui> settingsGui;
        std::unique_ptr<FilePickerGui> filePickerGui;
        std::unique_ptr<MainMenuGui> mainMenuGui;
        // Build all atlases before replacing any context. This is also
        // used at startup, when saved fonts may no longer be installed.
        auto applyGuiFonts=[&](const FrontendFonts& fonts,bool startup) {
            struct AtlasDelete {
                void operator()(ImFontAtlas* p)const {if(p)IM_DELETE(p);}
            };
            using Atlas=std::unique_ptr<ImFontAtlas,AtlasDelete>;
            Atlas menu(IM_NEW(ImFontAtlas)());
            Atlas settings(IM_NEW(ImFontAtlas)());
            Atlas picker(IM_NEW(ImFontAtlas)());
            if(!fm11::buildGuiFonts(*menu,fonts,startup) ||
               !fm11::buildGuiFonts(*settings,fonts,startup) ||
               !fm11::buildGuiFonts(*picker,fonts,startup))return false;
            const auto coversCatalog=[](ImFontAtlas& atlas) {
                for(const char* msg:fm11::i18n::guiMessages) {
                    const char* p=fm11::i18n::catalogMessage(msg);
                    while(*p) {
                        unsigned int cp=0;
                        // UTF-8 decoding is also used by the atlas builder.
                        const unsigned char first=static_cast<unsigned char>(*p++);
                        if(first<0x80)cp=first;
                        else {
                            int remaining=first<0xe0?1:first<0xf0?2:3;
                            cp=first & (remaining==1?0x1f:remaining==2?0x0f:0x07);
                            while(remaining-- && *p)cp=(cp<<6)|(static_cast<unsigned char>(*p++)&0x3f);
                        }
                        if(cp>=32 && (cp>IM_UNICODE_CODEPOINT_MAX ||
                           !atlas.Fonts[0]->FindGlyphNoFallback(static_cast<ImWchar>(cp))))return false;
                    }
                }
                return true;
            };
            const bool covered=coversCatalog(*menu) && coversCatalog(*settings) && coversCatalog(*picker);
            if(!startup && fm11::i18n::fontCoverage() && !covered)return false;
            if(startup)fm11::i18n::setFontCoverage(covered);
            settingsGui->replaceFont(settings.release());
            filePickerGui->replaceFont(picker.release());
            mainMenuGui->replaceFont(menu.get());
            const int oldMenuHeight=ui.menuHeight;
            ui.menuHeight=mainMenuGui->menuHeight();
            // Account for the actual font-dependent menu reservation.
            if(startup || ui.menuHeight!=oldMenuHeight)ui.resizeForAspect();
            menu.release();
            return true;
        };
        if(!noGui) {
            fm11::i18n::initialize();
            settingsGui=std::make_unique<SettingsGui>(effectiveConfig,ui.window);
            filePickerGui=std::make_unique<FilePickerGui>();
            settingsGui->setFilePicker(filePickerGui.get());
            mainMenuGui=std::make_unique<MainMenuGui>(
                ui.window,ui.renderer,ui.glContext);
            mainMenuGui->setFilePicker(filePickerGui.get());
            if(applyGuiFonts(config.frontendFonts,true))
                mainMenuGui->fontResult(fm11::GuiFontChoice{config.frontendFonts,false},true);
            else {
                ui.menuHeight=mainMenuGui->menuHeight();
                ui.resizeForAspect();
            }
        }
#endif
        if(noGui)
            std::cerr<<"FM-11 execution: headless (no SDL initialization)\n";
        else
            std::cerr<<"FM-11 renderer: "<<(ui.glRenderer?"OpenGL 3.3":"software")<<"\n";
        if(testKanji) {
            const std::string title="FM-11 Kanji level "+
                std::to_string(kanjiLevel)+" page 1/"+
                std::to_string(KanjiTestPattern::pages);
            SDL_SetWindowTitle(ui.window,title.c_str());
        }
        // Audio device owns an SDL callback but never touches guest CPU
        // state. A missing host audio device must not block OS boot.
        std::unique_ptr<SdlBeeper> audio;
        if(!noGui)
            audio=std::make_unique<SdlBeeper>(machine->systemBoard().beeperDevice());
        // CPU worker alone services the host endpoint and 8251A queues.
        // The readiness thread only wakes the CPU owner.
        std::unique_ptr<SerialBackend> serial;
        auto configureSerial=[&]() {
            serial.reset();
        if(mainBoard || main8088Enabled) {
            if(config.dipSerialMode==MachineConfig::SerialMode::Sync &&
               config.serial0!="pty" && config.serial0!="none")
                throw std::invalid_argument(
                    "DIPSW.serial_mode=sync is unsupported on physical termios ports");
            serial=std::make_unique<SerialBackend>(
                config.serial0,config.dipSerialBaudSwitches,
                config.serialRtsCts,
                config.dipSerialCd==MachineConfig::SerialCd::CdAndDsr);
            if(serial->enabled())
                std::cout<<(serial->physical()?"Serial device: ":"Serial PTY: ")
                         <<serial->label()<<"\n"<<std::flush;
        }
        };
        configureSerial();
        std::mutex cpuMutex;
        std::uint64_t serialControlRevision=0;
        auto serviceSerial=[&]() {
            if(!serial || !serial->enabled())return;
            auto uart=machine->systemBoard().usartDevice();
            const auto revision=serial->physical()?uart->hostControlRevision():0;
            if(!serial->needsService(uart->hostOutputReady(),revision!=serialControlRevision))return;
            auto bus=machine->lockMainBus();
            serial->beginService();
            serial->synchronize(*uart);
            serialControlRevision=revision;
            if(mainBoard)mainBoard->syncSerialIrq();
            serial->service(
                [&](unsigned char& ch) {
                    BYTE value=0;
                    if(!machine->systemBoard().takeSerialOutput(value))return false;
                    ch=value;return true;
                },
                [&](unsigned char ch,unsigned char errors){machine->systemBoard().queueSerialInput(ch,errors);});
            serial->endService();
        };
        if(!noGui)SDL_StartTextInput();
        bool running=true,paused=false;
        // Limit the paint cadence to approximately 32 ms.
        // Reveal only after the first complete frame at the configured size.
        bool initialWindowPending=!noGui;
        auto lastFrame=std::chrono::steady_clock::now()-std::chrono::milliseconds(32);
        DisplayFrameGate frameGate;
        bool redrawRequested=true;
        CpuSpeedMeter cpuMeter;
        std::atomic<std::uint64_t> parkedNs{0},parkedCount{0};
        auto cpuWorkerOwner=std::make_shared<WorkerGroup>();
        auto& cpuWorker=*cpuWorkerOwner;
        std::atomic<unsigned> cpuResumeGeneration{0};
        auto lastSpeedReport=std::chrono::steady_clock::now();
        bool wasPaused=false;
        bool workerFaultReported=false;

        // Independent hardware clocks: the PTM and sub-CPU workers are
        // unrelated to SDL rendering and the main CPU instruction pacing.
        std::atomic<DebugMonitor*> monitorProbe{nullptr};
        auto startWorkers=[&](bool startPaused=false) {
        if(startPaused)cpuWorker.pause();
        if(monitorEnabled)machine->setDisplayBreakProbe([&](std::uint32_t pc) {
            auto* mon=monitorProbe.load(std::memory_order_acquire);
            return !mon || !mon->needsProbe() ||
                   !mon->probe(DebugMonitor::Target::Sub,pc);
        });
        machine->systemBoard().setMainWakeObserver(
            [weak=std::weak_ptr<WorkerGroup>(cpuWorkerOwner)] {
                if(auto worker=weak.lock())worker->notify();
            });
        serialControlRevision=0;
        if(serial && serial->enabled()) {
            auto notify=[weak=std::weak_ptr<WorkerGroup>(cpuWorkerOwner)] {
                if(auto worker=weak.lock())worker->notify();
            };
            serial->startReadiness(notify);
            machine->systemBoard().usartDevice()->setHostOutputObserver(notify);
        }
        machine->systemBoard().enableCassetteCycleTiming();
        if(machine->boardCount())machine->startRealtimePtm(startPaused);
        if(machine->systemBoard().usartDevice()->hasClock())machine->startRealtimeSerial(startPaused);
        // Fast multi-record continuations also need an independent deadline.
        if(machine->boardCount())
            machine->startRealtimeDisks(config.floppySpeed,config.hddSpeed,startPaused);
        machine->startDisplayCpu(startPaused);

        if(machine->boardCount())cpuWorker.start("fm11-maincpu",
            [&,pacer=SdlCpuPacer(config.mainSpeed),
               lastTick=std::chrono::steady_clock::now(),
               generation=0u]() mutable {
                const auto observed=cpuWorker.wakeGeneration();
                const auto now=std::chrono::steady_clock::now();
                const auto requested=cpuResumeGeneration.load(std::memory_order_acquire);
                if(generation!=requested) {
                    generation=requested;
                    lastTick=now;
                    pacer.reset();
                }
                const auto elapsed=std::chrono::duration_cast<std::chrono::nanoseconds>(
                    now-lastTick);
                lastTick=now;
                pacer.addElapsed(elapsed);
                // Drain PTY input before executing the next CPU batch.
                // Running serial I/O here avoids SDL waiting to acquire
                // cpuMutex while the CPU continually executes instructions.
                serviceSerial();
                unsigned ran=0;
                bool parked=false,debuggerHalt=false;
                {
                    // One bounded batch is the main CPU's ownership boundary.
                    // No SDL renderer ever executes guest instructions.
                    std::unique_lock<std::mutex> cpuLock(cpuMutex,std::defer_lock);
                    // SDL samples CPU state only when speed reporting is enabled.
                    if(cpuSpeed)cpuLock.lock();
                    const auto limit=std::min<std::uint64_t>(instructions,512);
                    // Release between small groups so device workers can
                    // still acquire the bus promptly. IRQ and debugger
                    // checks remain at every individual instruction.
                    constexpr unsigned busGroup=16;
                    for(;ran<limit && pacer.ready() && !parked && !debuggerHalt;) {
                        auto bus=machine->lockMainBus();
                        const auto end=std::min<std::uint64_t>(limit,ran+busGroup);
                        for(;ran<end && pacer.ready();++ran) {
                            const auto* active=machine->activeBoard();
                            if(!active){parked=true;break;}
                            if(auto* mon=monitorProbe.load(std::memory_order_acquire)) {
                                if(mon->needsProbe() &&
                                   mon->probe(DebugMonitor::cpuTarget(machine->activeCpuType()),
                                              active->cpu().pc())) {
                                    debuggerHalt=true;
                                    break;
                                }
                            }
                            const auto activeType=cpuSpeed?machine->activeCpuType():CpuType::MC6809;
                            const auto hz=machine->activeCpuClockHz();
                            // Do not yield on guest hints while a debugger
                            // probe/watchpoint is active.
                            auto* idleMonitor=monitorProbe.load(std::memory_order_acquire);
                            if(!machine->executeRealtimeOneLocked(
                                   !idleMonitor || !idleMonitor->needsProbe())) {
                                parked=true;
                                break;
                            }
                            const auto guestCycles=machine->lastExecutionCycles();
                            pacer.consume(guestCycles,hz);
                            if(cpuSpeed) {
                                const auto card=activeType==CpuType::Z80
                                    ?CpuSpeedMeter::Card::Z80
                                    :(activeType==CpuType::I8088 || activeType==CpuType::NECV20)
                                        ?CpuSpeedMeter::Card::Main8088
                                        :CpuSpeedMeter::Card::Main6809;
                                cpuMeter.record(card,guestCycles);
                            }
                        }
                    }
                }
                // Flush guest output before yielding.
                serviceSerial();
                // No cycle credit accrues during HALT or guest idle hints.
                // PTY readiness and completed TX wake the CPU directly.
                // Only physical modem pins keep the 1 ms fallback.
                if(parked || debuggerHalt) {
                    pacer.reset();
                    const auto parkStart=std::chrono::steady_clock::now();
                    cpuWorker.waitFor(debuggerHalt?std::chrono::microseconds(200):
                        serial && serial->enabled() && serial->wantsModemPoll()?std::chrono::microseconds(1000):
                                                    std::chrono::microseconds(20000),
                        observed);
                    lastTick=std::chrono::steady_clock::now();
                    if(cpuSpeed && parked) {
                        parkedNs.fetch_add(static_cast<std::uint64_t>(
                            std::chrono::duration_cast<std::chrono::nanoseconds>(lastTick-parkStart).count()),
                            std::memory_order_relaxed);
                        parkedCount.fetch_add(1,std::memory_order_relaxed);
                    }
                } else if(!pacer.ready()) {
                    cpuWorker.waitFor(std::clamp(pacer.delay(),
                        std::chrono::nanoseconds(250000),
                        std::chrono::nanoseconds(1000000)),observed);
                } else if(ran==0) {
                    cpuWorker.waitFor(std::chrono::milliseconds(1),observed);
                }
            });

        };
        LightPenInput lightPen;
        auto deliverLightPen=[&](bool pressed,unsigned column,unsigned row) {
            machine->setDisplayPointerLightPen(pressed,column,row);
        };
        auto cancelLightPen=[&] {lightPen.cancel(deliverLightPen);};
        auto lightPenAllowed=[&] {
            if(!config.lightPenEnabled || noGui || paused || testKanji || workerFaultReported)return false;
#ifdef FM11_SETTINGS_GUI
            if((filePickerGui && filePickerGui->active()) ||
               (settingsGui && settingsGui->visible()) ||
               (mainMenuGui && mainMenuGui->wantsContinuousFrames()))return false;
#endif
            return true;
        };
        // Process releases and cancellation even if ImGui consumed the
        // event. Only an uncaptured guest-window button-down can start.
        auto processLightPen=[&](const SDL_Event& event,bool consumed) {
            if(!config.lightPenEnabled)return;
            const auto guestWindow=SDL_GetWindowID(ui.window);
            if(event.type==SDL_WINDOWEVENT && event.window.windowID==guestWindow) {
                switch(event.window.event) {
                case SDL_WINDOWEVENT_LEAVE:case SDL_WINDOWEVENT_FOCUS_LOST:
                case SDL_WINDOWEVENT_HIDDEN:case SDL_WINDOWEVENT_MINIMIZED:
                case SDL_WINDOWEVENT_RESIZED:case SDL_WINDOWEVENT_SIZE_CHANGED:
                case SDL_WINDOWEVENT_CLOSE:
                    cancelLightPen();break;
                default:break;
                }
                return;
            }
            if(event.type==SDL_MOUSEBUTTONUP && event.button.button==SDL_BUTTON_LEFT) {
                cancelLightPen();
                return;
            }
            const bool press=event.type==SDL_MOUSEBUTTONDOWN && event.button.button==SDL_BUTTON_LEFT;
            const bool motion=event.type==SDL_MOUSEMOTION;
            if(!press && (!motion || !lightPen.active()))return;
            const bool guest=(press?event.button.windowID:event.motion.windowID)==guestWindow;
            const bool leftDown=press || (event.motion.state&SDL_BUTTON_LMASK)!=0;
            if(consumed || !guest || !leftDown || !lightPenAllowed()) {
                cancelLightPen();
                return;
            }
            int windowW=0,windowH=0,outputW=0,outputH=0;
            SDL_GetWindowSize(ui.window,&windowW,&windowH);
            if(ui.glRenderer)SDL_GL_GetDrawableSize(ui.window,&outputW,&outputH);
            else if(SDL_GetRendererOutputSize(ui.renderer,&outputW,&outputH)!=0) {
                cancelLightPen();
                return;
            }
            // Sample the guest CRTC geometry and update the latch under
            // one display-bus lock, so mode changes cannot race mapping.
            auto guard=machine->lockDisplay();
            const auto& display=machine->displaySubsystem();
            const auto cell=lightPenCellAt(press?event.button.x:event.motion.x,
                press?event.button.y:event.motion.y,windowW,windowH,outputW,outputH,
                ui.menuHeight,unsigned(display.crtcRegister(1))*2u,display.crtcRegister(6));
            lightPen.update(press,leftDown,cell,deliverLightPen);
        };
        // Command execution is serialized on the SDL/UI thread.
        auto applyPauseState=[&]() {
            if(paused || workerFaultReported)cancelLightPen();
            if(workerFaultReported) {paused=true;wasPaused=true;return;}
            if(paused==wasPaused)return;
            if(paused) {
                cpuWorker.pause();
                machine->pauseRealtimePtm();
                machine->pauseRealtimeSerial();
                machine->pauseRealtimeDisks();
                machine->pauseDisplayCpu();
            } else {
                machine->resumeDisplayCpu();
                machine->resumeRealtimePtm();
                machine->resumeRealtimeSerial();
                machine->resumeRealtimeDisks();
                cpuResumeGeneration.fetch_add(1,std::memory_order_release);
                cpuWorker.resume();
            }
            if(cpuSpeed) {
                {std::lock_guard<std::mutex> cpuLock(cpuMutex);cpuMeter.reset();}
                parkedNs.store(0,std::memory_order_relaxed);
                parkedCount.store(0,std::memory_order_relaxed);
                lastSpeedReport=std::chrono::steady_clock::now();
            }
            wasPaused=paused;
        };
        std::unique_ptr<DebugMonitor> monitor;
        std::unique_ptr<MonitorInput> monitorInput;
        // Declared after all worker captures and before starting any worker.
        // Also runs during exception unwinding, before monitor/serial/machine
        // or captured stack locals can be destroyed.
        auto stopWorkers=[&]() noexcept {
            cpuWorker.stop();
            if(machine) {
                machine->stopRealtimeDisks();
                machine->stopDisplayCpu();
                machine->stopRealtimePtm();
                machine->stopRealtimeSerial();
            }
            monitorProbe.store(nullptr,std::memory_order_release);
        };
        OnScopeExit workerCleanup{[&]() noexcept {
            stopWorkers();
            try {if(machine)machine->systemBoard().finishCassette();}
            catch(const std::exception& e) {
                std::cerr<<"fm11-sdl: cassette flush failed: "<<e.what()<<"\n";
            }
        }};
        if(monitorEnabled) {
            // Install hooks and initial breakpoints before starting any worker.
            monitor=std::make_unique<DebugMonitor>(*machine,[&](bool stop) {
                paused=stop;applyPauseState();
            });
            for(const auto& addr:startupBreakpoints) {
                // Accept exactly one address token, using the monitor's CPU
                // selection, parsing and range checks.
                if(addr.empty() || addr.find_first_of(" \t\r\n")!=std::string::npos)
                    throw std::invalid_argument("invalid --breakpoint address: "+addr);
                const auto result=monitor->execute("b "+addr,paused);
                if(result.rfind("Breakpoint set: ",0)!=0)
                    throw std::invalid_argument("--breakpoint "+addr+": "+result);
                monitor->emit(result);
            }
            monitorInput=std::make_unique<MonitorInput>();
            monitor->emit("FM-11 Debug Monitor. Type help.\n"+monitor->prompt());
            monitorProbe.store(monitor.get(),std::memory_order_release);
        }
        startWorkers();
#ifdef FM11_SETTINGS_GUI
        // GUI Reset always cold-boots a new Machine. Keep the old guest
        // parked for rollback until ROMs and current media are reopened.
        // Machine::reset remains available for hardware-level reset tests.
        auto runGuiReset=[&](bool restorePaused) {
            cancelLightPen();
            redrawRequested=true;
            const bool apply=settingsGui->hasPendingApply();
            std::string error;
            try {
                if(apply) {
                    if(testKanji)
                        throw std::runtime_error("Applying pending configuration is unavailable in display test mode");
                    // Validate before interrupting the running guest.
                    (void)serializeMachineConfig(settingsGui->applied());
                }
                paused=true;
                applyPauseState();
                if(!imageSync.syncPending())
                    throw std::runtime_error("host disk image synchronization failed");
                machine->systemBoard().finishCassette();
                const auto oldTapePosition=machine->systemBoard().cassettePosition();

                if(testKanji) {
                    // The ROM gallery is not a running guest machine.
                    machine->reset();
                    if(monitor)monitor->clearResetStop();
                    cpuResumeGeneration.fetch_add(1,std::memory_order_release);
                } else {
                    // No guest worker may retain references into old Machine.
                    cpuWorker.stop();
                    machine->stopDisplayCpu();
                    machine->stopRealtimePtm();
                    machine->stopRealtimeSerial();
                    machine->stopRealtimeDisks();
                    monitorProbe.store(nullptr,std::memory_order_release);

                    auto oldMonitor=std::move(monitor);
                    auto oldMachine=std::move(machine);
                    auto oldFloppies=std::move(liveFloppies);
                    auto oldSerial=std::move(serial);
                    auto oldAudio=std::move(audio);
                    const auto oldConfig=config;
                    const auto oldRomPath=romPath,oldRom6809=rom6809,oldRom8088=rom8088;
                    const auto oldAnk=ankPath,oldKanji=kanjiPath,oldKanji2=kanji2Path;
                    const auto oldFloppyPath=floppyPath;
                    const auto oldBootDip=bootDip;
                    const auto oldMainBoard=mainBoard;
                    const auto oldZ80=z80Enabled,old8088=main8088Enabled;
                    const auto oldHigh=high;
                    auto startNewWorkers=[&](bool originalPause) {
                        cpuResumeGeneration.fetch_add(1,std::memory_order_release);
                        cpuWorker.resetForRestart();
                        startWorkers(true);
                        workerFaultReported=false;
                        // Workers are born parked; no guest instruction or
                        // timer event can run before observer installation.
                        wasPaused=true;
                        paused=true;
                        if(monitorEnabled && !monitor) {
                            monitor=std::make_unique<DebugMonitor>(*machine,[&](bool stop) {
                                paused=stop;
                                applyPauseState();
                            });
                            monitorProbe.store(monitor.get(),std::memory_order_release);
                            monitor->emit("FM-11 Debug Monitor: machine reconfigured.\n"+
                                          monitor->prompt());
                        } else if(monitor)
                            monitorProbe.store(monitor.get(),std::memory_order_release);
                        paused=originalPause;
                        applyPauseState();
                    };

                    try {
                        if(apply) {
                            config=settingsGui->applied();
                            romPath=config.displayRom;
                            rom6809=config.main6809Rom;
                            rom8088=config.main8088Rom;
                            ankPath=config.ankRom;
                            kanjiPath=config.kanjiRom;
                            kanji2Path=config.kanji2Rom;
                            bootDip=config.bootDip();
                        } else {
                            // Retain actual running settings, including CLI
                            // ROM/DIP overrides and live media changes.
                            if(oldFloppies)
                                oldFloppies->copyMountedPaths(config.floppy2d,config.floppy2hd);
                        }
                        // Explicit CLI startup media was already reflected
                        // in SettingsGui. Do not reapply its old override.
                        floppyPath.clear();
                        machine=std::make_unique<Machine>();
                        configureMachine(false);
                        if(config.cmtEnabled && oldConfig.cmtEnabled && !config.cmtImage.empty() && config.cmtImage==oldConfig.cmtImage)
                            machine->systemBoard().seekCassette(oldTapePosition);
                        if(apply) {
                            configureSerial();
                            if(serial && oldSerial)
                                serial->inheritTermiosRestoreFrom(*oldSerial);
                        }
                        // Without a configuration change preserve the host
                        // serial endpoint (in particular the existing PTY).
                        else serial=std::move(oldSerial);
                    } catch(...) {
                        // Keep the old machine and its mounts unchanged.
                        const auto failure=std::current_exception();
                        liveFloppies.reset();
                        serial.reset();
                        machine.reset();
                        imageSync.pruneUnreferencedImages();
                        machine=std::move(oldMachine);
                        liveFloppies=std::move(oldFloppies);
                        serial=std::move(oldSerial);
                        audio=std::move(oldAudio);
                        monitor=std::move(oldMonitor);
                        config=oldConfig;
                        romPath=oldRomPath;rom6809=oldRom6809;rom8088=oldRom8088;
                        ankPath=oldAnk;kanjiPath=oldKanji;kanji2Path=oldKanji2;
                        floppyPath=oldFloppyPath;
                        bootDip=oldBootDip;
                        mainBoard=oldMainBoard;
                        z80Enabled=oldZ80;
                        main8088Enabled=old8088;
                        high=oldHigh;
                        startNewWorkers(restorePaused);
                        std::rethrow_exception(failure);
                    }

                    // The new configuration is complete and validated:
                    // the old guest may now be released.
                    oldMonitor.reset();
                    oldAudio.reset();
                    oldSerial.reset();
                    oldFloppies.reset();
                    oldMachine.reset();
                    imageSync.pruneUnreferencedImages();
                    audio=std::make_unique<SdlBeeper>(
                        machine->systemBoard().beeperDevice());
                    if(apply)high=config.displayHeight==400;
                    const double oldAspect=ui.aspect,oldScale=ui.scale;
                    ui.aspect=configuredAspect();
                    ui.scale=config.displayScale;
                    if(high!=oldHigh)ui.setMode(high);
                    else if(ui.aspect!=oldAspect || ui.scale!=oldScale)
                        ui.resizeForAspect();
                    frameGate=DisplayFrameGate{};
                    // Leave the new workers parked until reset finalization.
                    startNewWorkers(true);
                }
                std::cerr<<(apply?"reset with staged configuration":
                             testKanji?"display reset":"machine reset (cold boot)")
                         <<" (previously "<<(restorePaused?"paused":"running")<<")\n";
            } catch(const std::exception& e) {
                error=e.what();
            }
            // A successful GUI reset starts a new boot even if the debugger
            // or F2 had parked the old guest. Failed validation/rollback
            // retains the previous guest run state.
            settingsGui->resetResult(error,apply && error.empty());
            paused=guiResetPausedAfter(restorePaused,error.empty());
            applyPauseState();
        };
#endif
        if(noGui) {
            headlessStopRequested=0;
            std::signal(SIGINT,requestHeadlessStop);
            std::signal(SIGTERM,requestHeadlessStop);
            std::cout<<"FM-11 headless mode active";
            if(monitorEnabled)std::cout<<" (monitor on stdin)";
            std::cout<<"\n"<<std::flush;
        }
        const auto headlessStart=std::chrono::steady_clock::now();
        SDL_Event pendingEvent{};
        bool havePendingEvent=false;
        while(running) {
            if(noGui) {
                if(headlessStopRequested)running=false;
                if(runForMs && std::chrono::steady_clock::now()-headlessStart>=
                     std::chrono::milliseconds(runForMs))running=false;
                if(!running)break;
            }
            if(!noGui) {
            SDL_Event event;
            // WaitEventTimeout consumes one event. Dispatch it first, then
            // drain the queue, including when a GUI handler uses continue.
            auto nextEvent=[&]() {
                if(havePendingEvent) {
                    event=pendingEvent;
                    havePendingEvent=false;
                    return true;
                }
                return SDL_PollEvent(&event)!=0;
            };
            while(nextEvent()) {
                // Audio wakeups are independent of the video frame gate.
                if(audio && SdlBeeper::isWakeEvent(event))continue;
                // Invalidate before GUI handlers consume events. Expose,
                // resize, menu interaction and settings changes must repaint
                // even when guest video is unchanged.
                redrawRequested=true;
                bool consumed=false;
#ifdef FM11_SETTINGS_GUI
                consumed=(filePickerGui && filePickerGui->processEvent(event)) ||
                         (settingsGui && settingsGui->processEvent(event)) ||
                         (mainMenuGui && mainMenuGui->processEvent(event));
#endif
                processLightPen(event,consumed);
                if(consumed)continue;
#ifdef FM11_SETTINGS_GUI
                if(event.type==SDL_KEYDOWN &&
                   event.key.keysym.sym==SDLK_F10 &&
                   sdlHostShortcutModifiers(event.key.keysym.mod)) {
                    if(!event.key.repeat) {
                        cancelLightPen();
                        settingsGui->toggle();
                    }
                    continue;
                }
#endif
                if(event.type==SDL_QUIT)running=false;
#ifdef FM11_SETTINGS_GUI
                // With two SDL windows, closing the CRT does not necessarily
                // generate SDL_QUIT. Closing Settings only hides that window.
                if(event.type==SDL_WINDOWEVENT &&
                   event.window.event==SDL_WINDOWEVENT_CLOSE &&
                   event.window.windowID==SDL_GetWindowID(ui.window))running=false;
#endif
                if(event.type==SDL_TEXTINPUT && !paused && !testKanji) {
                    for(const unsigned char* p=reinterpret_cast<const unsigned char*>(event.text.text);
                        *p;++p) {
                        // The original keyboard queue carries 8-bit codes;
                        // UTF-8 multibyte input needs a separate keymap.
                        if(*p>=0x20 && *p<0x7f) {
                            machine->enqueueDisplayKeyCode(*p);
                        }
                    }
                }
                if(event.type==SDL_KEYDOWN &&
                   sdlGuestKeyDownAllowed(event.key,testKanji,
#ifdef FM11_SETTINGS_GUI
                                          true
#else
                                          false
#endif
                                          )) {
                    const auto sym=event.key.keysym.sym;
                    const auto mod=event.key.keysym.mod;
                    if(testKanji && sym==SDLK_F3) {
                        if(machine->displaySubsystem().kanji2Installed()) {
                            kanjiLevel=3-kanjiLevel;
                            kanjiPage=0;
                            KanjiTestPattern::paint(
                                machine->systemBoard().displaySubsystem(),kanjiPage,kanjiLevel);
                            const std::string title="FM-11 Kanji level "+
                                std::to_string(kanjiLevel)+" page 1/"+
                                std::to_string(KanjiTestPattern::pages);
                            SDL_SetWindowTitle(ui.window,title.c_str());
                        }
                    } else if(testKanji && (sym==SDLK_PAGEDOWN || sym==SDLK_PAGEUP)) {
                        const unsigned next=sym==SDLK_PAGEDOWN
                            ?(kanjiPage+1)%KanjiTestPattern::pages
                            :(kanjiPage+KanjiTestPattern::pages-1)%KanjiTestPattern::pages;
                        if(next!=kanjiPage) {
                            kanjiPage=next;
                            KanjiTestPattern::paint(
                                machine->systemBoard().displaySubsystem(),kanjiPage,kanjiLevel);
                            const unsigned first=kanjiPage*KanjiTestPattern::glyphsPerPage;
                            const unsigned last=std::min(
                                first+KanjiTestPattern::glyphsPerPage,
                                KanjiTestPattern::glyphCount)-1;
                            std::ostringstream title;
                            title<<"FM-11 Kanji level "<<kanjiLevel
                                 <<" page "<<(kanjiPage+1)
                                 <<"/"<<KanjiTestPattern::pages
                                 <<" (glyph "<<std::hex<<std::uppercase
                                 <<first<<"-"<<last<<")";
                            SDL_SetWindowTitle(ui.window,title.str().c_str());
                        }
                    } else if(sym==SDLK_F2 && !testKanji && sdlHostShortcutModifiers(mod))paused=!paused;
                    else if(sym==SDLK_F1 && !testKanji && sdlHostShortcutModifiers(mod)) {
                        cancelLightPen();
                        high=!high;
                        ui.setMode(high);
                    } else if(sym==SDLK_F12 && sdlHostShortcutModifiers(mod)) {
                        running=false;
                    } else if(!paused && !testKanji) {
                        // Physical/special keys come from SDL_KEYDOWN; printable
                        // characters (including Space) come from SDL_TEXTINPUT.
                        // Non-ASCII FM-11 codes match the original KeyCode.h.
                        const auto code=sdlGuestKeyCode(sym,mod);
                        if(code) {
                            machine->enqueueDisplayKeyCode(code);
                        }
                    }
                }
            }
            } // No SDL event polling in --no-gui mode.
            if(monitor && monitor->breakPending()) {
                paused=true;
                applyPauseState();
                monitor->emit(monitor->takeBreak());
                monitor->emit(monitor->prompt());
            }
            applyPauseState();
#ifdef FM11_SETTINGS_GUI
            if(settingsGui) {
                const bool resetRequested=settingsGui->takeResetRequest();
                const auto requests=settingsGui->takeFddRequests();
                const auto tape=settingsGui->takeCmtRequest();
                const auto printer=settingsGui->takePrinterRequest();
                const bool hasFddRequests=std::any_of(requests.begin(),requests.end(),
                    [](const auto& request){return request.has_value();});
                if(resetRequested || hasFddRequests || tape || printer) {
                    redrawRequested=true;
                    const bool restorePaused=paused;
                    paused=true;
                    applyPauseState();
                    bool exchangeFailed=false;
                    // Finish every pending live exchange before taking the
                    // staged configuration snapshot or resetting the CPUs.
                    // Do not let the guest run between exchanges and reset.
                    for(const auto& request:requests) {
                        if(!request)continue;
                        std::string error;
                        try {
                            if(!liveFloppies)
                                throw std::runtime_error("no FDD controller has been initialized");
                            auto bus=machine->lockMainBus();
                            if(request->channel==0 && !request->path.empty() && machine->systemBoard().romBootCard().installed())
                                throw std::runtime_error("2D FDD unavailable while ROM card is installed");
                            const bool aborted=liveFloppies->exchange(
                                request->channel,request->drive,request->path);
                            if(aborted) {
                                for(std::size_t n=0;n<machine->boardCount();++n) {
                                    auto& board=machine->board(n);
                                    if(auto* cpu=dynamic_cast<Main6809Board*>(&board))
                                        cpu->abortFloppyMediaTransfer(request->channel);
                                    if(auto* cpu=dynamic_cast<Main8088Board*>(&board))
                                        cpu->bus().setDmaRequest(request->channel,false);
                                }
                                std::cerr<<"Interrupted active FDD operation for media exchange\n";
                            }
                            std::cerr<<(request->path.empty()?"Ejected ":"Mounted ")
                                     <<(request->channel?"2HD":"2D")<<" FDD"
                                     <<request->drive<<": "<<request->path<<"\n";
                        } catch(const std::exception& e) {
                            error=e.what();
                            exchangeFailed=true;
                        }
                        settingsGui->finishFddRequest(*request,error);
                    }
                    if(tape) {
                        std::string error;
                        try {
                            if(testKanji || !config.cmtEnabled)throw std::runtime_error("cassette unavailable");
                            auto bus=machine->lockMainBus();
                            auto& board=machine->systemBoard();
                            using Action=SettingsGui::CmtRequest::Action;
                            switch(tape->action) {
                            case Action::Mount:
                                board.exchangeCassette(tape->path,CassetteDevice::Mode::Auto);
                                config.cmtImage=tape->path;
                                config.cmtRecord=config.cmtReadOnly=false;
                                break;
                            case Action::Eject:
                                board.exchangeCassette({},CassetteDevice::Mode::Play);
                                config.cmtImage.clear();
                                config.cmtRecord=config.cmtReadOnly=false;
                                break;
                            case Action::Rewind:
                                board.seekCassette({});
                                break;
                            case Action::Previous:
                                board.seekCassetteRecord(false);
                                break;
                            case Action::Next:
                                board.seekCassetteRecord(true);
                                break;
                            case Action::End:
                                board.seekCassetteEnd();
                                break;
                            }
                        } catch(const std::exception& e) {
                            error=e.what();
                            exchangeFailed=true;
                        }
                        settingsGui->finishCmtRequest(*tape,error);
                    }
                    if(printer) {
                        std::string error;
                        try {
                            if(testKanji || !config.printerEnabled)throw std::runtime_error("printer unavailable");
                            // Allocate before opening the sink, and update the
                            // running path only after a successful exchange.
                            auto path=printer->path;
                            auto bus=machine->lockMainBus();
                            machine->systemBoard().attachPrinter(path,printer->mode);
                            config.printerOutput.swap(path);
                        } catch(const std::exception& e) {
                            error=e.what();
                            exchangeFailed=true;
                        }
                        settingsGui->finishPrinterRequest(*printer,error);
                    }
                    if(resetRequested && !exchangeFailed) {
                        runGuiReset(restorePaused);
                    } else {
                        // A failed exchange must not boot the wrong medium.
                        // Retain staged hardware settings for a later Reset.
                        paused=restorePaused;
                        applyPauseState();
                    }
                }
            }
#endif
            if(monitorInput && monitor && !workerFaultReported) {
                std::string line;
                while(monitorInput->pop(line)) {
                    monitor->recordInput(line);
                    monitor->emit(monitor->execute(line,paused));
                    monitor->emit(monitor->prompt());
                }
            }
            // CPU, PTM and display execution are independently scheduled.
            // The SDL thread only services host events and paints frames.
            if(!paused && !testKanji && !machine->boardCount()) {
                if(noGui)std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            // A worker failure is not a normal guest halt. Preserve the
            // GUI for inspection/reset, but stop further guest execution.
            // Headless runs retain a nonzero exit status for automation.
            if(!workerFaultReported) {
                auto failure=cpuWorker.workerFailure();
                if(!failure)failure=machine->workerFailure();
                if(failure) {
                    if(noGui)std::rethrow_exception(failure);
                    workerFaultReported=true;
                    paused=true;
                    // Quiesce all workers before exposing state to the UI.
                    // Avoid pauseRealtimeDisks(), which performs guest I/O
                    // catch-up and could repeat the very same failure.
                    stopWorkers();
                    wasPaused=true;
                    std::string message="Emulation worker failed; reset required";
                    try {std::rethrow_exception(failure);}
                    catch(const std::exception& e) {message+=": ";message+=e.what();}
                    catch(...) {message+=": unknown exception";}
                    std::cerr<<message<<"\n";
                    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR,
                        "FM-11",message.c_str(),nullptr);
                    redrawRequested=true;
                }
            }
            if(workerFaultReported) {paused=true;wasPaused=true;}
            if(cpuSpeed && !paused && machine->boardCount()) {
                const auto reportNow=std::chrono::steady_clock::now();
                const auto reportElapsed=reportNow-lastSpeedReport;
                if(reportElapsed>=std::chrono::seconds(1)) {
                    CpuSpeedMeter::Sample sample;
                    {std::lock_guard<std::mutex> cpuLock(cpuMutex);
                     sample=cpuMeter.take(reportElapsed);}
                    const auto hz6809=mainBoard?mainBoard->cpuClockHz():0;
                    const auto hzZ80=z80Enabled?machine->clockZ80Hz():0;
                    const auto hz8088=main8088Enabled?machine->clock8088Hz():0;
                    std::cerr<<std::fixed<<std::setprecision(3)
                             <<"CPU speed wall="<<sample.wallSeconds<<"s"
                             <<" 6809="<<sample.main6809.cycles<<" T"
                             <<" ("<<sample.mhz(CpuSpeedMeter::Card::Main6809)
                             <<" MHz, "<<sample.main6809.instructions<<" ins)"
                             ;
                    if(z80Enabled)
                        std::cerr<<" Z80="<<sample.z80.cycles<<" T"
                                 <<" ("<<sample.mhz(CpuSpeedMeter::Card::Z80)
                                 <<" MHz, "<<sample.z80.instructions<<" ins)";
                    if(main8088Enabled)
                        std::cerr<<" 8088/V20="<<sample.main8088.cycles<<" T"
                                 <<" ("<<sample.mhz(CpuSpeedMeter::Card::Main8088)
                                 <<" MHz, "<<sample.main8088.instructions<<" ins)";
                    std::cerr<<" target=";
                    if(config.mainSpeed==0)std::cerr<<"unlimited";
                    else std::cerr<<config.mainSpeed<<"x";
                    std::cerr<<" display_target=";
                    const auto subSpeed=machine->displayCpuEffectiveSpeed();
                    if(!subSpeed)std::cerr<<"unlimited";
                    else std::cerr<<subSpeed<<"x ("<<machine->displayCpuRealtimeClockHz()/1000000.0<<" MHz)";
                    std::cerr<<" guest/wall="
                             <<sample.progressRatio(hz6809,hzZ80,hz8088)<<"x"
                             <<" [main CPU only; SYNC/CWAI lowers ratio]\n";
                    const auto idleNs=parkedNs.exchange(0,std::memory_order_relaxed);
                    const auto waits=parkedCount.exchange(0,std::memory_order_relaxed);
                    std::ostringstream waitInfo;
                    {
                        auto bus=machine->lockMainBus();
                        const auto* active=machine->activeBoard();
                        if(active) {
                            waitInfo<<" pc="<<std::hex<<active->cpu().pc();
                            if(mainBoard && active==static_cast<const CpuBoard*>(mainBoard)) {
                                const auto w=mainBoard->cpuWaitState();
                                const auto& c=dynamic_cast<const Cpu6x09&>(active->cpu());
                                waitInfo<<" state="<<(w==Cpu6x09::WaitState::Cwai?"CWAI":
                                    w==Cpu6x09::WaitState::Sync?"SYNC":"RUN")
                                    <<" cc="<<unsigned(c.registers().cc)
                                    <<" irq="<<unsigned(mainBoard->cachedIrqStatus())
                                    <<std::dec<<" accepted="<<mainBoard->acceptedIrqCount()
                                    <<" ptm="<<mainBoard->ptmIrqAssertCount();
                            }
                        }
                    }
                    std::cerr<<"CPU wait parked="<<100.0*idleNs/1e9/sample.wallSeconds
                             <<"% waits="<<waits<<waitInfo.str()<<"\n";
                    lastSpeedReport=reportNow;
                }
            }
            // SDL audio initialization/open/close is frontend-owned, never
            // performed under guest or callback locks.
            if(audio)audio->service();
            const auto frameTime=std::chrono::steady_clock::now();
            if(!noGui && frameTime-lastFrame>=std::chrono::milliseconds(32)) {
                lastFrame=frameTime;
                const unsigned cursorTick=static_cast<unsigned>(
                    std::chrono::duration_cast<std::chrono::milliseconds>(
                        frameTime.time_since_epoch()).count()/32);
                const bool hasAnk=!ankPath.empty() && !testKanji;
                const auto frameState=DisplayFrameState::capture(*machine,high,hasAnk,
                                                                 testKanji,scanlines,paused,cursorTick);
                bool force=redrawRequested;
#ifdef FM11_SETTINGS_GUI
                force=force || mainMenuGui->wantsContinuousFrames() || settingsGui->visible();
#endif
                // Capture the cheap key before the actual snapshot. If a guest
                // write races between them, the next check may repaint once
                // unnecessarily, but can never lose the write.
                if(frameGate.needsFrame(frameState,force)) {
                    redrawRequested=false;
            if(ui.glRenderer) {
                // Only the snapshot copy is serialized with the sub-CPU.
                // All OpenGL uploads, uniforms, drawing and swap occur after
                // releasing the display-bus lock.
#ifdef FM11_SETTINGS_GUI
                // The settings SDL_Renderer may switch the current OpenGL
                // context. Restore the guest renderer's context explicitly.
                if(SDL_GL_MakeCurrent(ui.window,ui.glContext)!=0)
                    throw std::runtime_error(SDL_GL_GetCurrentContext()?
                        "cannot restore guest OpenGL context":SDL_GetError());
#endif
                const auto snapshot=OpenGlRenderer::capture(*machine,!ankPath.empty() && !testKanji);
                int outputW=0,outputH=0;
                SDL_GL_GetDrawableSize(ui.window,&outputW,&outputH);
#ifdef FM11_SETTINGS_GUI
                int windowW=0,windowH=0;
                SDL_GetWindowSize(ui.window,&windowW,&windowH);
                const int menuPixels=displayMenuPixels(mainMenuGui->menuHeight(),windowH,outputH);
#endif
                ui.glRenderer->render(snapshot,high,!ankPath.empty() && !testKanji,
                                       outputW,outputH,cursorTick,scanlines,
#ifdef FM11_SETTINGS_GUI
                                       menuPixels
#else
                                       0
#endif
                                       );
#ifdef FM11_SETTINGS_GUI
                settingsGui->setCmtStatus(machine->systemBoard().cassetteStatus());
                {
                    auto bus=machine->lockMainBus();
                    settingsGui->setPrinterStatus(machine->systemBoard().printerStatus(),config.printerOutput);
                }
                mainMenuGui->render(*settingsGui,config,paused,running,ui.aspect,ui.scale,ui.maxScale());
#endif
                SDL_GL_SwapWindow(ui.window);
            } else {
                DisplayBitmap::Frame frame{};
                {
                auto displayGuard=machine->lockDisplay();
                frame=machine->boardCount() && !testKanji ?
                    DisplayBitmap::captureGuestFrame(machine->displaySubsystem(),high) :
                    machine->captureDisplayFrame(high);
                // Original SubCpu::OnDraw derives both layers from FD A0.
                // In particular, loading a font does NOT enable text by itself.
                if(machine->boardCount()) {
                    const BYTE control=machine->mainDisplayControl();
                    if((control&0x0c)==0) {
                        std::fill(frame.argb.begin(),frame.argb.end(),0xff000000u);
                    } else {
                        // Original PalTab is a lookup of eight four-bit indices.
                        for(auto& pixel:frame.argb) {
                            unsigned index=0;
                            if(pixel&0x00ff0000u)index|=1;
                            if(pixel&0x0000ff00u)index|=2;
                            if(pixel&0x000000ffu)index|=4;
                            pixel=DisplayBitmap::referenceColor(
                                machine->mainDisplayPalette(index));
                        }
                    }
                    if((control&0x03)!=0 && !ankPath.empty())
                        DisplayBitmap::compositeText(frame,machine->displaySubsystem());
                } else if(!ankPath.empty() && !testKanji) {
                    DisplayBitmap::compositeText(frame,machine->displaySubsystem());
                }
                if(!testKanji && !ankPath.empty() &&
                   (!machine->boardCount() || (machine->mainDisplayControl()&0x03)!=0))
                    DisplayBitmap::compositeCursor(frame,machine->displaySubsystem(),cursorTick);
                } // release display bus before SDL texture upload/draw
                if(SDL_UpdateTexture(ui.texture,nullptr,frame.argb.data(),
                                     640*static_cast<int>(sizeof(std::uint32_t)))!=0)
                    throw std::runtime_error(SDL_GetError());
                // Both renderers use the same guest viewport geometry.
                int outputW=0,outputH=0;
                if(SDL_GetRendererOutputSize(ui.renderer,&outputW,&outputH)!=0)
                    throw std::runtime_error(SDL_GetError());
#ifdef FM11_SETTINGS_GUI
                int windowW=0,windowH=0;
                SDL_GetWindowSize(ui.window,&windowW,&windowH);
                const int menuPixels=displayMenuPixels(mainMenuGui->menuHeight(),windowH,outputH);
#else
                const int menuPixels=0;
#endif
                const int availableHeight=std::max(0,outputH-menuPixels);
                const auto geometry=displayGeometry(outputW,availableHeight);
                const SDL_Rect destination{geometry.x,menuPixels+geometry.y,
                                           geometry.w,geometry.h};
                // The emulator image stays untouched. Paint the letterbox
                // margins dark gray, and draw a one-pixel border OUTSIDE
                // the screen rectangle whenever those pixels are visible.
                if(SDL_SetRenderDrawColor(ui.renderer,48,52,56,255)!=0)
                    throw std::runtime_error(SDL_GetError());
                if(SDL_RenderClear(ui.renderer)!=0)
                    throw std::runtime_error(SDL_GetError());
                if(SDL_RenderCopy(ui.renderer,ui.texture,nullptr,&destination)!=0)
                    throw std::runtime_error(SDL_GetError());
                // Optional CRT scanline mask on alternate doubled rows.
                if(!high && scanlines) {
                    SDL_SetRenderDrawBlendMode(ui.renderer,SDL_BLENDMODE_BLEND);
                    SDL_SetRenderDrawColor(ui.renderer,0,0,0,128);
                    for(int line=0;line<200;++line) {
                        const int y0=(line*2+1)*destination.h/400;
                        const int y1=(line*2+2)*destination.h/400;
                        const SDL_Rect stripe{destination.x,
                            destination.y+y0,destination.w,y1-y0};
                        if(stripe.h>0)SDL_RenderFillRect(ui.renderer,&stripe);
                    }
                    SDL_SetRenderDrawBlendMode(ui.renderer,SDL_BLENDMODE_NONE);
                }
                const SDL_Rect border{
                    destination.x-1,destination.y-1,
                    destination.w+2,destination.h+2
                };
                if(SDL_SetRenderDrawColor(ui.renderer,144,148,152,255)!=0)
                    throw std::runtime_error(SDL_GetError());
                if(SDL_RenderDrawRect(ui.renderer,&border)!=0)
                    throw std::runtime_error(SDL_GetError());
#ifdef FM11_SETTINGS_GUI
                settingsGui->setCmtStatus(machine->systemBoard().cassetteStatus());
                {
                    auto bus=machine->lockMainBus();
                    settingsGui->setPrinterStatus(machine->systemBoard().printerStatus(),config.printerOutput);
                }
                mainMenuGui->render(*settingsGui,config,paused,running,ui.aspect,ui.scale,ui.maxScale());
#endif
                SDL_RenderPresent(ui.renderer);
                }
                    frameGate.presented(frameState);
                }
            }
            // SDL events wake the frontend immediately. Guest-only video
            // changes are detected at the existing frame deadline; monitor
            // requests and active auxiliary GUI windows use a shorter bound.
            bool interactive=false;
#ifdef FM11_SETTINGS_GUI
            if(settingsGui)settingsGui->render();
            if(filePickerGui)filePickerGui->render();
            // Every context has finished rendering. Validate all three
            // atlases before touching any live renderer texture or font.
            if(mainMenuGui) {
                // The actual ImGui bar height is known after rendering.
                if(ui.menuHeight!=mainMenuGui->menuHeight()) {
                    ui.menuHeight=mainMenuGui->menuHeight();
                    ui.resizeForAspect();
                    redrawRequested=true;
                }
                if(const auto requested=mainMenuGui->takeScaleRequest()) {
                    if(*requested>=MachineConfig::minDisplayScale && *requested<=ui.maxScale()) {
                        ui.scale=config.displayScale=*requested;
                        settingsGui->setDisplayScale(*requested);
                        ui.resizeForAspect();
                        redrawRequested=true;
                        try {
                            saveDisplayScale(*requested,configPath);
                            mainMenuGui->scaleResult({});
                        } catch(const std::exception& e) {
                            mainMenuGui->scaleResult(std::string(fm11::i18n::translate("Scale applied, but save failed: "))+e.what());
                        }
                    } else mainMenuGui->scaleResult(fm11::i18n::translate("Scale does not fit the screen."));
                }
                if(const auto choice=mainMenuGui->takeFontRequest()) {
                    const bool ok=applyGuiFonts(choice->fonts,false);
                    std::string error;
                    if(ok) {
                        redrawRequested=true;
                        if(choice->save) {
                            try {
                                saveFrontendFonts(choice->fonts,configPath);
                            } catch(const std::exception& e) {
                                error=std::string(fm11::i18n::translate("Font applied, but save failed: "))+e.what();
                            }
                        }
                    }
                    mainMenuGui->fontResult(*choice,ok,error);
                }
            }
            interactive=(settingsGui && settingsGui->visible()) ||
                        (filePickerGui && filePickerGui->active()) ||
                        (mainMenuGui && mainMenuGui->wantsContinuousFrames());
#endif
            if(!lightPenAllowed())cancelLightPen();
            if(!running)break;
            // Menu rendering may refine its height on the first frame.
            // If that resized the hidden window, draw again before showing it.
            if(initialWindowPending && !redrawRequested) {
                SDL_SetWindowPosition(ui.window,SDL_WINDOWPOS_CENTERED,SDL_WINDOWPOS_CENTERED);
                SDL_ShowWindow(ui.window);
                initialWindowPending=false;
                // Some SDL backends discard rendering to hidden windows.
                // Repaint on the first visible frame regardless of guest changes.
                redrawRequested=true;
            }
            if(noGui)std::this_thread::sleep_for(std::chrono::milliseconds(1));
            else {
                const auto untilFrame=lastFrame+std::chrono::milliseconds(32)-
                                      std::chrono::steady_clock::now();
                const int timeout=frontendWaitMilliseconds(untilFrame,
                                                            interactive || bool(monitorInput));
                if(timeout>0)
                    havePendingEvent=SDL_WaitEventTimeout(&pendingEvent,timeout)!=0;
            }
        }
        // The worker probes retain a non-owning monitor pointer. Stop
        // every worker before destroying the monitor to avoid use-after-free.
        stopWorkers();
        machine->systemBoard().finishCassette();
        monitorInput.reset();
        monitor.reset();
        // No whole-image rewrite on exit. Ensure all immediately pwrite'd
        // disk updates are fdatasync'd after emulated writers have stopped.
        if(!imageSync.shutdown()) {
            std::cerr<<"fm11-sdl: final disk image sync failed\\n";
            return 1;
        }
        return 0;
    } catch(const std::exception& e) {
        std::cerr<<"fm11-sdl: "<<e.what()<<"\n";
        return 1;
    }
}
