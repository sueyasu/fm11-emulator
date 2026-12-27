#include "FloppyDevice.h"
#include "MdcHddDevice.h"
#include "Main8088Bus.h"
#include <array>
#include <vector>
#include <cstdint>

int main() {
    FloppyDevice f;
    std::array<BYTE,1024> data{};
    if(f.writeSector(0,0,data.data()) ||
       f.writeSector(2,0,data.data()) ||
       f.writeSector(0,0,data.data(),4))return 1;
    f.load2d(std::vector<BYTE>(327680,0x55));
    if(f.writeSector(0,1,data.data()) ||
       f.writeSector(0,327680,data.data()) ||
       f.writeSector(0,0,nullptr))return 2;
    if(!f.beginSector(0,0,0,1,0,true))return 3;
    for(unsigned i=0;i<128;++i)f.transferWrite(0,0x77);
    f.load2d(std::vector<BYTE>(327680,0x33));
    for(unsigned i=0;i<256;++i)f.transferWrite(0,0x99);
    if(f.raw2d()[0]!=0x33 || f.raw2d()[255]!=0x33 ||
       f.transferPosition(0)!=f.transferLength(0))return 4;
    f.load2hd(std::vector<BYTE>(FloppyDevice::padded2hdSize,0x11));
    if(!f.beginSector(1,0,0,2,0,true))return 5;
    f.transferWrite(1,0x77);
    f.load2hd(std::vector<BYTE>(77u*2*8*1024,0x22));
    for(unsigned i=0;i<1024;++i)f.transferWrite(1,0x99);
    if(f.raw2hd()[256]!=0x22 || f.raw2hd()[1024]!=0x22)return 6;
    if(!f.beginSector(1,0,0,2,0,true))return 7;
    for(unsigned i=0;i<1024;++i)f.transferWrite(1,0x66);
    if(f.transferStatus(1)!=0 || f.raw2hd()[1024]!=0x66)return 8;
    // Deterministic register traffic across all MDC command bytes,
    // with invalid units, CHR/LBA and transfer lengths.
    MdcHddDevice m;
    m.load(std::vector<BYTE>(256*32,0x44));
    m.setDmaTransfer([](unsigned,bool,std::vector<BYTE>&){return false;});
    for(bool timed:{false,true}) {
        m.enableTiming(timed);
        for(unsigned cmd=0;cmd<256;++cmd)
            for(BYTE v:{BYTE{0},BYTE{0xff},BYTE{0x55},BYTE{0xaa}}) {
                m.write(0xc2,v);
                m.write(0xc0,BYTE(cmd));
                for(unsigned i=0;i<10;++i)m.write(0xc1,v);
                m.advanceNanoseconds(10000000000ULL);
                for(unsigned i=0;i<16;++i)(void)m.read(0xc1);
            }
    }
    return 0;
}
