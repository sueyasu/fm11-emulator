#include "Main6809Board.h"
#include <vector>
#include <memory>
#include <iostream>

int main()
{
    Main6809Board board(CpuType::MC6809);
    board.reset();
    std::vector<BYTE> image(40*2*16*256);
    for(unsigned i=0;i<256;++i)image[i]=BYTE(i^0x5a);
    board.loadFloppy2d(image);
    board.writeCpu(0xfd19,0); // track
    board.writeCpu(0xfd1a,1); // sector
    board.writeCpu(0xfd1c,0); // side
    board.writeCpu(0xfd1d,0); // drive
    board.writeCpu(0xfd40,0x20); // DMA address 2000h
    board.writeCpu(0xfd41,0x00);
    board.writeCpu(0xfd42,0x01); // 256-byte count
    board.writeCpu(0xfd43,0x00);
    board.writeCpu(0xfd50,0x04); // DMA enabled, channel 0
    board.writeCpu(0xfd51,0x01); // other channel unaffected
    board.writeCpu(0xfd55,0x0f);
    // Software cannot set bit 7 of the channel control register.
    board.writeCpu(0xfd50,0x84);
    if(board.readCpu(0xfd50)!=0x04)return 1;
    board.writeCpu(0xfd18,0x80); // FDC read via DMA -> actual completion
    if((board.readCpu(0xfd55)&0x80)==0)return 2;
    if((board.readCpu(0xfd50)&0x80)==0)return 3;
    if((board.readCpu(0xfd50)&0x80)!=0)return 4;
    if((board.readCpu(0xfd55)&0x80)!=0)return 5;
    if(board.readCpu(0xfd51)!=0x01)return 6;
    for(unsigned i=0;i<256;++i)
        if(board.readCpu(WORD(0x2000+i))!=BYTE(i^0x5a))return 7;
    // Two real completions, independently masked and acknowledged.
    auto floppy=std::make_shared<FloppyDevice>();
    floppy->load2d(image);
    floppy->load2hd(std::vector<BYTE>(77u*2*26*256,0x33));
    board.setFloppyDevice(floppy);
    // The replacement FDC has fresh registers, not the old CHS values.
    board.writeCpu(0xfd19,0);
    board.writeCpu(0xfd1a,1);
    board.writeCpu(0xfd1c,0);
    board.writeCpu(0xfd1d,0);
    board.writeCpu(0xfd40,0x20);board.writeCpu(0xfd41,0);
    board.writeCpu(0xfd42,1);board.writeCpu(0xfd43,0);
    board.writeCpu(0xfd50,4);
    board.writeCpu(0xfd18,0x80);
    board.writeCpu(0xfd35,0);
    board.writeCpu(0xfd31,0);
    board.writeCpu(0xfd34,1);
    board.writeCpu(0xfd32,1);
    board.writeCpu(0xfd44,0x30);board.writeCpu(0xfd45,0);
    board.writeCpu(0xfd46,1);board.writeCpu(0xfd47,0);
    board.writeCpu(0xfd51,4);
    board.writeCpu(0xfd30,0x80);
    if(board.readCpu(0xfd18)!=0)return 13;
    if(board.readCpu(0xfd30)!=0)return 14;
    if(board.readCpu(0xfd42)!=0 || board.readCpu(0xfd43)!=0 ||
       board.readCpu(0xfd46)!=0 || board.readCpu(0xfd47)!=0)return 15;
    for(unsigned mask=0;mask<16;++mask) {
        board.writeCpu(0xfd55,BYTE(mask));
        const bool irq=(mask&3)!=0;
        const BYTE icr=board.readCpu(0xfd55), status=board.readCpu(0xfd03);
        if(icr!=BYTE(mask|(irq?0x80:0)) || bool(status&0x10)!=irq) {
            std::cerr<<std::hex<<"mask="<<mask<<" FD55="<<unsigned(icr)
                     <<" FD03="<<unsigned(status)<<'\n';
            return 8;
        }
    }
    if((board.readCpu(0xfd50)&0x80)==0)return 9;
    if(board.readCpu(0xfd55)!=0x8f ||
       !(board.readCpu(0xfd03)&0x10))return 10;
    if((board.readCpu(0xfd51)&0x80)==0)return 11;
    if(board.readCpu(0xfd55)!=0x0f ||
       (board.readCpu(0xfd03)&0x10))return 12;
    // FD57 acknowledges the common IRQ without consuming channel DEND.
    board.writeCpu(0xfd42,1);board.writeCpu(0xfd43,0);
    board.writeCpu(0xfd50,4);board.writeCpu(0xfd18,0x80);
    board.writeCpu(0xfd46,1);board.writeCpu(0xfd47,0);
    board.writeCpu(0xfd51,4);board.writeCpu(0xfd30,0x80);
    if(board.readCpu(0xfd55)!=0x8f)return 16;
    board.writeCpu(0xfd57,0xff);
    if(board.readCpu(0xfd57)!=0 || board.readCpu(0xfd55)!=0x0f ||
       (board.readCpu(0xfd03)&0x10))return 17;
    // Mask changes do not resurrect an acknowledged completion.
    board.writeCpu(0xfd55,0);
    board.writeCpu(0xfd55,0x0f);
    if(board.readCpu(0xfd55)!=0x0f)return 18;
    if((board.readCpu(0xfd50)&0x80)==0)return 19;
    if((board.readCpu(0xfd51)&0x80)==0)return 20;
    // A fresh transfer raises a new IRQ, even after FD57 acknowledge.
    board.writeCpu(0xfd42,1);board.writeCpu(0xfd43,0);
    board.writeCpu(0xfd50,4);board.writeCpu(0xfd18,0x80);
    if(board.readCpu(0xfd55)!=0x8f ||
       !(board.readCpu(0xfd03)&0x10))return 21;
    return 0;
}
