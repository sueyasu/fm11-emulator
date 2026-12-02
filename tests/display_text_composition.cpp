#include "DisplayBitmap.h"
#include "DisplaySubsystem.h"
#include <cstdint>
#include <iostream>

int main() {
    // Independent expected compatibility colors; cover all intensities.
    constexpr std::uint32_t colors[]={0xff000000u,0xff0000c0u,0xffc00000u,
        0xffc000c0u,0xff00c000u,0xff00c0c0u,0xffc0c000u,0xffc0c0c0u,
        0xff606060u,0xff0000ffu,0xffff0000u,0xffff00ffu,0xff00ff00u,
        0xff00ffffu,0xffffff00u,0xffffffffu};
    for(unsigned i=0;i<16;++i)
        if(DisplayBitmap::referenceColor(i)!=colors[i])return 24;
    DisplaySubsystem display;
    DisplaySubsystem::AnkRomImage ank{};
    ank[65*16]=0x01;    // low bit is LEFTMOST pixel in reference shader
    ank[65*16+1]=0x02;  // second row, next pixel
    display.loadAnkRom(ank);
    auto setCrtc=[&](BYTE reg,BYTE value) {
        display.writeMemory(0xafee,reg);
        display.writeMemory(0xafef,value);
    };
    setCrtc(1,40); // 80 columns, 8 pixels each
    setCrtc(6,25); // 25 rows, 16 source scanlines each
    display.writeMemory(0x8000,65);
    display.writeMemory(0x8001,0x07);
    auto high=DisplayBitmap::captureFrame(display,true);
    DisplayBitmap::compositeText(high,display);
    if(high.argb[0]!=0xffc0c0c0u || high.argb[1]!=0xff000000u)return 1;
    if(high.argb[640+1]!=0xffc0c0c0u || high.argb[640]!=0xff000000u)return 2;
    if(high.argb[8]!=0xff000000u)return 3;
    // Each 200-line pixel covers two ANK raster lines. Both must
    // contribute, otherwise fine horizontal strokes disappear.
    auto low=DisplayBitmap::captureFrame(display,false);
    DisplayBitmap::compositeText(low,display);
    if(low.argb[0]!=0xffc0c0c0u ||
       low.argb[1]!=0xffc0c0c0u ||
       low.argb[640+1]!=0xff000000u)return 4;
    // The final baseline must not become a two-row-thick horizontal
    // stroke after combining 16 ANK rasters into eight 200-line rows.
    DisplaySubsystem baselineDisplay;
    DisplaySubsystem::AnkRomImage baselineAnk{};
    baselineAnk[66*16+12]=0x7e;
    baselineAnk[66*16+13]=0x7e;
    baselineAnk[66*16+14]=0x7e;
    baselineAnk[66*16+15]=0x7e;
    baselineDisplay.loadAnkRom(baselineAnk);
    baselineDisplay.writeMemory(0xafee,1);
    baselineDisplay.writeMemory(0xafef,40);
    baselineDisplay.writeMemory(0xafee,6);
    baselineDisplay.writeMemory(0xafef,25);
    baselineDisplay.writeMemory(0x8000,66);
    baselineDisplay.writeMemory(0x8001,7);
    auto baselineLow=DisplayBitmap::captureFrame(baselineDisplay,false);
    DisplayBitmap::compositeText(baselineLow,baselineDisplay);
    if(baselineLow.argb[6*640+1]!=0xffc0c0c0u ||
       baselineLow.argb[7*640+1]!=0xff000000u)return 18;
    // A genuinely new isolated bottom-row pixel remains visible.
    baselineAnk[66*16+15]=0x7f;
    baselineDisplay.loadAnkRom(baselineAnk);
    baselineLow=DisplayBitmap::captureFrame(baselineDisplay,false);
    DisplayBitmap::compositeText(baselineLow,baselineDisplay);
    if(baselineLow.argb[7*640]!=0xffc0c0c0u ||
       baselineLow.argb[7*640+1]!=0xff000000u)return 19;
    auto baselineHigh=DisplayBitmap::captureFrame(baselineDisplay,true);
    DisplayBitmap::compositeText(baselineHigh,baselineDisplay);
    if(baselineHigh.argb[14*640+1]!=0xffc0c0c0u ||
       baselineHigh.argb[15*640+1]!=0xffc0c0c0u)return 20;

    // Match CSubCpu::SubCRTC and OnDraw: R13=1 starts four
    // bytes (two character/attribute cells) into the 4 KiB CRAM.
    display.writeMemory(0x8000,0);
    display.writeMemory(0x8004,65);
    display.writeMemory(0x8005,0x07);
    setCrtc(13,1);
    high=DisplayBitmap::captureFrame(display,true);
    DisplayBitmap::compositeText(high,display);
    if(high.argb[0]!=0xffc0c0c0u)return 5;
    // A reversed space paints its full cell, matching fm11.hlsl.
    display.writeMemory(0x8004,0x20);
    display.writeMemory(0x8005,0x0a);
    high=DisplayBitmap::captureFrame(display,true);
    DisplayBitmap::compositeText(high,display);
    if(high.argb[0]!=0xffc00000u ||
       high.argb[7]!=0xffc00000u ||
       high.argb[8]!=0xff000000u)return 6;
    // R12 writes do not change the active start until a subsequent R13
    // write, even if the new R13 value is identical to the previous one.
    display.writeMemory(0x8004,65);
    display.writeMemory(0x8005,7);
    setCrtc(12,1);
    if(display.textStartAddress()!=4)return 7;
    high=DisplayBitmap::captureFrame(display,true);
    DisplayBitmap::compositeText(high,display);
    if(high.argb[0]!=0xffc0c0c0u)return 8;
    setCrtc(13,1);
    if(display.textStartAddress()!=1028)return 9;
    display.writeMemory(0x8404,65);
    display.writeMemory(0x8405,7);
    high=DisplayBitmap::captureFrame(display,true);
    DisplayBitmap::compositeText(high,display);
    if(high.argb[0]!=0xffc0c0c0u)return 10;

    // Original start wraps at 0x0800 before scaling to byte offsets.
    setCrtc(12,4);
    setCrtc(13,0);
    if(display.textStartAddress()!=0)return 11;
    // The 6845 cursor is drawn by the frontend, not written to text RAM.
    // Verify steady, disabled, two blink periods and AFE0 position bit.
    DisplaySubsystem cursorDisplay;
    auto setCursorReg=[&](BYTE reg,BYTE value) {
        cursorDisplay.writeMemory(0xafee,reg);
        cursorDisplay.writeMemory(0xafef,value);
    };
    setCursorReg(1,40);
    setCursorReg(6,25);
    setCursorReg(9,15); // 16 hardware rasters per character
    setCursorReg(10,14);             // steady underline, first raster 14
    setCursorReg(11,15);
    setCursorReg(14,0);
    setCursorReg(15,0);
    auto cf=DisplayBitmap::captureFrame(cursorDisplay,true);
    DisplayBitmap::compositeCursor(cf,cursorDisplay,0);
    if(cf.argb[14*640]!=0xffffffffu || cf.argb[13*640]!=0xff000000u)return 12;
    setCursorReg(10,0x2e);          // hidden
    cf=DisplayBitmap::captureFrame(cursorDisplay,true);
    DisplayBitmap::compositeCursor(cf,cursorDisplay,0);
    if(cf.argb[14*640]!=0xff000000u)return 13;
    setCursorReg(10,0x4e);          // blink at 16-frame intervals
    cf=DisplayBitmap::captureFrame(cursorDisplay,true);
    DisplayBitmap::compositeCursor(cf,cursorDisplay,16);
    if(cf.argb[14*640]!=0xff000000u)return 14;
    setCursorReg(10,0x6e);          // blink at 32-frame intervals
    cf=DisplayBitmap::captureFrame(cursorDisplay,true);
    DisplayBitmap::compositeCursor(cf,cursorDisplay,16);
    if(cf.argb[14*640]!=0xffffffffu)return 15;
    cursorDisplay.writeMemory(0xafe0,0x20);
    cf=DisplayBitmap::captureFrame(cursorDisplay,true);
    DisplayBitmap::compositeCursor(cf,cursorDisplay,0);
    if(cf.argb[14*640]!=0xff000000u || cf.argb[14*640+8]!=0xffffffffu)
        return 16;
    // An underline on *only* odd raster 15 must survive in low mode.
    setCursorReg(10,15);
    setCursorReg(11,15);
    cursorDisplay.writeMemory(0xafe0,0);
    cf=DisplayBitmap::captureFrame(cursorDisplay,false);
    DisplayBitmap::compositeCursor(cf,cursorDisplay,0);
    if(cf.argb[7*640]!=0xffffffffu || cf.argb[6*640]!=0xff000000u)
        return 17;
    // ESC . 67 07 in a hardware eight-raster mode (R9=7):
    // hardware raster 7 must map to the bottom of a 16-line cell,
    // not to its middle. Verify both output resolutions.
    setCursorReg(9,7);
    setCursorReg(10,0x67);
    setCursorReg(11,7);
    cf=DisplayBitmap::captureFrame(cursorDisplay,true);
    DisplayBitmap::compositeCursor(cf,cursorDisplay,0);
    for(unsigned y=0;y<16;++y)
        if(cf.argb[y*640]!=(y>=14?0xffffffffu:0xff000000u))return 21;
    cf=DisplayBitmap::captureFrame(cursorDisplay,false);
    DisplayBitmap::compositeCursor(cf,cursorDisplay,0);
    for(unsigned y=0;y<8;++y)
        if(cf.argb[y*640]!=(y==7?0xffffffffu:0xff000000u))return 22;
    // Full-height cursor remains full-height with eight rasters.
    setCursorReg(10,0x40);
    cf=DisplayBitmap::captureFrame(cursorDisplay,true);
    DisplayBitmap::compositeCursor(cf,cursorDisplay,0);
    for(unsigned y=0;y<16;++y)
        if(cf.argb[y*640]!=0xffffffffu)return 23;
    // Odd cell heights exercise the conversion from logical raster
    // boundaries to output rows. Also verify reverse-video tails,
    // text RAM wrap and preservation of the graphics background.
    DisplaySubsystem odd;
    auto reg=[&](BYTE index,BYTE value){odd.writeMemory(0xafee,index);odd.writeMemory(0xafef,value);};
    reg(1,20);reg(6,23);reg(12,3);reg(13,255);
    const unsigned start=odd.textStartAddress();
    odd.writeMemory(0x8000+start,32);
    odd.writeMemory(0x8000+((start+1)&4095u),0x2a);
    for(bool high:{false,true}) {
        DisplayBitmap::Frame f;
        f.height=high?400:200;
        f.argb.assign(640*f.height,0xff123456u);
        DisplayBitmap::compositeText(f,odd);
        for(unsigned y=0;y<f.height;++y)
            for(unsigned x=0;x<640;++x) {
                const auto expected=(y*400/f.height<17 && x<16)?0xffff0000u:0xff123456u;
                if(f.argb[y*640+x]!=expected)return 25;
            }
    }
    std::cout<<"PASS: CRTC start latch/scale/wrap, 200-line ANK strokes, cursor modes and raster\\n";
    return 0;
}
