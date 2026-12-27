#include "Machine.h"
#include "Main6809Board.h"
#include "Main8088Board.h"
#include "LiveFloppyMounts.h"
#include <array>
#include <filesystem>
#include <fstream>
#include <memory>
#include <unistd.h>

namespace {
struct TempDir {
    std::filesystem::path path;
    ~TempDir() {std::error_code ec;std::filesystem::remove_all(path,ec);}
};
void makeImage(const std::string& path,std::size_t length,BYTE value) {
    std::ofstream out(path,std::ios::binary);
    std::vector<BYTE> bytes(length,value);
    out.write(reinterpret_cast<const char*>(bytes.data()),bytes.size());
    if(!out)throw std::runtime_error("cannot create test image");
}
struct Guest {
    std::unique_ptr<Machine> machine;
    std::shared_ptr<LiveFloppyMounts> mounts;
};
using Paths=std::array<std::string,4>;
Guest createGuest(HostImageSync& sync,CpuType type,unsigned ram,
                  const Paths& dd,const Paths& hd) {
    Guest guest;
    guest.machine=std::make_unique<Machine>();
    if(type==CpuType::I8088)
        guest.machine->addBoard(std::make_unique<Main8088Board>(type));
    else
        guest.machine->addBoard(std::make_unique<Main6809Board>(type));
    guest.machine->setRamKiB(ram);
    guest.machine->setActiveBoard(0);
    guest.mounts=std::make_shared<LiveFloppyMounts>(
        guest.machine->systemBoard().floppyDevice(),sync);
    guest.mounts->installWriters();
    for(unsigned d=0;d<4;++d) {
        guest.mounts->exchange(0,d,dd[d]);
        guest.mounts->exchange(1,d,hd[d]);
    }
    guest.machine->reset();
    return guest;
}
}
int main() {
    char name[]="/tmp/fm11-cold-reset-XXXXXX";
    if(!::mkdtemp(name))return 1;
    TempDir dir{name};
    const auto a=(dir.path/"a.img").string();
    const auto b=(dir.path/"b.img").string();
    const auto hd=(dir.path/"hd.img").string();
    makeImage(a,327680,0x11);
    makeImage(b,327680,0x22);
    makeImage(hd,FloppyDevice::compact2hdSize,0x33);
    bool failSync=false;
    HostImageSync sync(std::chrono::hours(1),[&](int fd) {
        if(failSync){errno=EIO;return -1;}
        return ::fdatasync(fd);
    });
    Paths ddPaths{a,b,"",""},hdPaths{"","",hd,""};
    auto old=createGuest(sync,CpuType::MC6809,256,ddPaths,hdPaths);
    auto& board=static_cast<Main6809Board&>(old.machine->board(0));
    board.writePhysical(0x1234,0xa5);
    old.machine->systemBoard().displaySubsystem().writeShared(12,0x5a);
    auto& fdc=old.machine->systemBoard().floppyRef();
    // Exchange the startup disk and eject the other drive.
    old.mounts->exchange(0,1,{});
    old.mounts->exchange(0,0,b);
    if(!fdc.beginSector(0,0,0,1,0,true))return 2;
    for(unsigned i=0;i<256;++i)fdc.transferWrite(0,0x77);
    if(!fdc.beginSector(0,0,0,2,0,true))return 3;
    fdc.transferWrite(0,0x88);
    // Failed final synchronization must not discard the old guest.
    failSync=true;
    if(sync.syncPending())return 4;
    if(old.mounts->path(0,0)!=b || fdc.canExchangeMedia(0,0))return 5;
    failSync=false;
    if(!sync.syncPending())return 6;
    old.mounts->copyMountedPaths(ddPaths,hdPaths);
    if(ddPaths[0]!=b || !ddPaths[1].empty() || hdPaths[2]!=hd)return 7;
    // Stage a new guest while the previous instance is still alive.
    // A bad mount must not mutate the old guest or its media.
    auto invalid=ddPaths;
    invalid[1]=(dir.path/"missing.img").string();
    try {auto failed=createGuest(sync,CpuType::I8088,128,invalid,hdPaths);return 8;}
    catch(const std::runtime_error&) {}
    if(board.readPhysical(0x1234)!=0xa5 || fdc.raw2d(0)[0]!=0x77 ||
       fdc.canExchangeMedia(0,0))return 9;
    sync.pruneUnreferencedImages();
    auto fresh=createGuest(sync,CpuType::MC6809,256,ddPaths,hdPaths);
    auto& freshBoard=static_cast<Main6809Board&>(fresh.machine->board(0));
    auto& newFdc=fresh.machine->systemBoard().floppyRef();
    if(freshBoard.readPhysical(0x1234)!=0 ||
       fresh.machine->systemBoard().displaySubsystem().readShared(12)!=0)return 10;
    if(!newFdc.canExchangeMedia(0,0) || newFdc.has2d(1) ||
       !newFdc.has2hd(2) || newFdc.raw2d(0)[0]!=0x77 ||
       newFdc.raw2d(0)[256]!=0x22)return 11;
    // Replace old guest; callbacks must target the new mount owner.
    old=std::move(fresh);
    sync.pruneUnreferencedImages();
    auto& current=old.machine->systemBoard().floppyRef();
    if(!current.beginSector(1,0,0,1,2,true))return 12;
    for(unsigned i=0;i<128;++i)current.transferWrite(1,0x66);
    if(!sync.syncPending())return 13;
    old.mounts->copyMountedPaths(ddPaths,hdPaths);
    auto changed=createGuest(sync,CpuType::I8088,128,ddPaths,hdPaths);
    if(changed.machine->activeCpuType()!=CpuType::I8088 ||
       changed.machine->ramKiB()!=128)return 14;
    auto& changedFdc=changed.machine->systemBoard().floppyRef();
    if(changedFdc.raw2d(0)[0]!=0x77 || changedFdc.has2d(1) ||
       changedFdc.raw2hd(2)[0]!=0x66)return 15;
    if(!sync.shutdown())return 16;
    return 0;
}
