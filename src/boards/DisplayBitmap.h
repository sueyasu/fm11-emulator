#pragma once
#include "DisplaySubsystem.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

// Diagnostic interpretation of a single raw 1-bpp VRAM plane, not the
// final FM-11 color/plane decoder. 640 * 200 / 8 = 16000 bytes.
// Keeping it independent of the CPU and display-control flags makes the
// hardware-specific renderer replaceable once the VRAM banking is known.
class DisplayBitmap {
public:
    static constexpr std::size_t kWidth=640;
    static constexpr std::size_t kHeight=200;
    static constexpr std::size_t kBytesPerLine=kWidth/8;
    using Pixels=std::array<std::uint8_t,kWidth*kHeight>;

    // 192 KiB can hold four 640x200 3-plane pages (48 KiB per page).
    // This decoder treats each page as three consecutive 16 KiB planes.
    // The hardware's actual CPU-side bank mapping and plane order remain
    // unverified; the output is an RGB-bit index, not a palette color.
    static constexpr std::size_t kColorPageBytes=0xc000;
    static constexpr std::size_t kColorPlaneBytes=0x4000;
    static constexpr std::size_t kColorPages=
        DisplaySubsystem::kPhysicalVramSize/kColorPageBytes;
    static Pixels decodeColorPage(const DisplaySubsystem& display,
                                  std::size_t page) {
        if(page>=kColorPages)
            throw std::out_of_range("display color page");
        Pixels output{};
        const auto& memory=display.physicalVram();
        const auto base=page*kColorPageBytes;
        for(std::size_t y=0;y<kHeight;++y)
            for(std::size_t x=0;x<kWidth;++x) {
                const auto pos=y*kBytesPerLine+x/8;
                const auto shift=7-(x%8);
                unsigned color=0;
                for(std::size_t plane=0;plane<3;++plane)
                    color|=((memory[base+plane*kColorPlaneBytes+pos]>>shift)&1u)<<plane;
                output[y*kWidth+x]=static_cast<std::uint8_t>(color);
            }
        return output;
    }

    // Diagnostic 640x400 mode: 32 KiB per plane, three planes per
    // 96 KiB page. 192 KiB physical VRAM holds two such pages.
    // Plane order and CPU-side bank selection remain hardware-dependent.
    static constexpr std::size_t kHighHeight=400;
    static constexpr std::size_t kHighPlaneBytes=0x8000;
    static constexpr std::size_t kHighPageBytes=3*kHighPlaneBytes;
    static constexpr std::size_t kHighPages=
        DisplaySubsystem::kPhysicalVramSize/kHighPageBytes;
    using HighPixels=std::array<std::uint8_t,kWidth*kHighHeight>;

    static HighPixels decodeHighColorPage(const DisplaySubsystem& display,
                                          std::size_t page) {
        if(page>=kHighPages)
            throw std::out_of_range("display high-resolution page");
        HighPixels output{};
        const auto& memory=display.physicalVram();
        const auto base=page*kHighPageBytes;
        for(std::size_t y=0;y<kHighHeight;++y)
            for(std::size_t x=0;x<kWidth;++x) {
                const auto pos=y*kBytesPerLine+x/8;
                const auto shift=7-(x%8);
                unsigned color=0;
                for(std::size_t plane=0;plane<3;++plane)
                    color|=((memory[base+plane*kHighPlaneBytes+pos]>>shift)&1u)<<plane;
                output[y*kWidth+x]=static_cast<std::uint8_t>(color);
            }
        return output;
    }

    // Graphics scanout uses three separate
    // 64KiB VRAM planes, unlike the earlier diagnostic contiguous layout.
    // In 200-line mode each plane contains four 16KiB page slots;
    // in 400-line mode each plane contains two 32KiB page slots.
    static Pixels decodeGraphics200(const DisplaySubsystem& display,
                                    std::size_t page) {
        if(page>=4)throw std::out_of_range("graphics 200-line page");
        Pixels output{};
        const auto& memory=display.physicalVram();
        for(std::size_t pos=0;pos<kBytesPerLine*kHeight;++pos) {
            const auto address=(page*0x4000+((display.graphicsDisplayAddress()+pos)&0x7fff))&0xffff;
            for(unsigned bit=0;bit<8;++bit) {
                const auto shift=7-bit;
                unsigned index=0;
                for(unsigned plane=0;plane<3;++plane)
                    index|=((memory[plane*0x10000+address]>>shift)&1u)<<plane;
                output[pos*8+bit]=static_cast<std::uint8_t>(index);
            }
        }
        return output;
    }

    static HighPixels decodeGraphics400(const DisplaySubsystem& display,
                                        std::size_t page) {
        if(page>=2)throw std::out_of_range("graphics 400-line page");
        HighPixels output{};
        const auto& memory=display.physicalVram();
        for(std::size_t pos=0;pos<kBytesPerLine*kHighHeight;++pos) {
            const auto address=(page*0x8000+((display.graphicsDisplayAddress()+pos)&0x7fff))&0xffff;
            for(unsigned bit=0;bit<8;++bit) {
                const auto shift=7-bit;
                unsigned index=0;
                for(unsigned plane=0;plane<3;++plane)
                    index|=((memory[plane*0x10000+address]>>shift)&1u)<<plane;
                output[pos*8+bit]=static_cast<std::uint8_t>(index);
            }
        }
        return output;
    }

    static Pixels decodeSelectedGraphics200(const DisplaySubsystem& display) {
        return decodeGraphics200(display,display.graphicsDisplayPage());
    }
    static HighPixels decodeSelectedGraphics400(const DisplaySubsystem& display) {
        return decodeGraphics400(display,display.graphicsDisplayPage()>>1);
    }

    // Digital 8-color RGB palette: low 3 index bits map to R/G/B.
    // The array is frontend-friendly ARGB8888, independent of SDL.
    using ArgbPixels=std::array<std::uint32_t,kWidth*kHeight>;
    static std::uint32_t colorArgb(unsigned c) {
        return 0xff000000u | ((c&1u)?0x00ff0000u:0u) |
            ((c&2u)?0x0000ff00u:0u) | ((c&4u)?0x000000ffu:0u);
    }
    static ArgbPixels toArgb(const Pixels& indexes) {
        ArgbPixels out{};
        for(std::size_t i=0;i<out.size();++i) {
            out[i]=colorArgb(indexes[i]);
        }
        return out;
    }

    // Frontend frame capture. A caller chooses the display height explicitly
    // until mode-select bits have been verified against the original ROM.
    // All RGB conversion is done in one call on a copied pixel buffer;
    // neither the sub CPU state nor physical VRAM is changed.
    struct Frame {
        std::size_t width=kWidth;
        std::size_t height=0;
        std::uint64_t revision=0;
        std::vector<std::uint32_t> argb;
    };
    static Frame captureFrame(const DisplaySubsystem& display,bool highResolution) {
        Frame frame{};
        frame.height=highResolution?kHighHeight:kHeight;
        frame.revision=display.videoRevision();
        if(highResolution) {
            const auto pixels=decodeSelectedGraphics400(display);
            frame.argb.resize(pixels.size());
            for(std::size_t i=0;i<pixels.size();++i)
                frame.argb[i]=colorArgb(pixels[i]);
        } else {
            const auto pixels=decodeSelectedGraphics200(display);
            const auto image=toArgb(pixels);
            frame.argb.assign(image.begin(),image.end());
        }
        return frame;
    }

    // Guest scanout geometry is independent of the host presentation height.
    // Keep the explicit diagnostic captureFrame API unchanged.
    static Frame captureGuestFrame(const DisplaySubsystem& display,bool highPresentation) {
        if(!display.graphicsDisplayConfigured())
            return captureFrame(display,highPresentation);
        const unsigned options=display.graphicsDisplayOptions();
        const bool highGraphics=(options&0x40)!=0;
        Frame frame=captureFrame(display,highGraphics);
        const unsigned mask=options&7;
        const auto rgbMask=colorArgb(mask);
        for(auto& pixel:frame.argb)pixel&=rgbMask;
        const unsigned outputHeight=highPresentation?kHighHeight:kHeight;
        if(frame.height!=outputHeight) {
            std::vector<std::uint32_t> scaled(kWidth*outputHeight);
            for(unsigned y=0;y<outputHeight;++y) {
                const auto source=y*frame.height/outputHeight;
                std::copy_n(frame.argb.begin()+source*kWidth,kWidth,
                            scaled.begin()+y*kWidth);
            }
            frame.argb=std::move(scaled);
            frame.height=outputHeight;
        }
        return frame;
    }

    // Retain the established digital palette convention. Bit 0 selects
    // blue, bit 1 red, bit 2 green. Bit 3 selects intensity; bright black
    // is rendered gray. These are compatibility RGB levels, not calibrated
    // measurements of the analog monitor output.
    static std::uint32_t referenceColor(unsigned index) {
        const unsigned rgb=index&7u;
        const unsigned level=(index&8u)?255u:192u;
        if(rgb==0)return (index&8u)?0xff606060u:0xff000000u;
        return 0xff000000u | ((rgb&2u)?level<<16:0u)
                           | ((rgb&4u)?level<<8:0u)
                           | ((rgb&1u)?level:0u);
    }

private:
    struct TextGrid {
        unsigned columns,rows,width,height;
        explicit TextGrid(const DisplaySubsystem& d)
            :columns(unsigned(d.crtcRegister(1))*2u),rows(d.crtcRegister(6)),
             width(columns?640u/columns:0),height(rows?400u/rows:0) {}
        bool valid() const {return columns && columns<=160 && rows && rows<=100 && width && height;}
    };
    // Convert a logical 400-line raster boundary into the first output
    // row at or beyond that boundary, including odd-height text cells.
    static unsigned outputRow(unsigned raster,unsigned height) {
        return (raster*height+399u)/400u;
    }
    static unsigned glyphMask(const DisplaySubsystem& d,BYTE ch,unsigned line,
                              unsigned cellHeight,bool low) {
        if(ch==0 || ch==32 || line>=16)return 0;
        unsigned bits=d.ankGlyphRow(ch,line);
        if(low && line+1<16 && line+1<cellHeight) {
            bits|=d.ankGlyphRow(ch,line+1);
            if(line==14) {
                const unsigned common=bits & (unsigned(d.ankGlyphRow(ch,12)) |
                                             unsigned(d.ankGlyphRow(ch,13)));
                if(common & (common>>1) & (common>>2))bits &= ~common;
            }
        }
        return bits;
    }
public:
    // Paint character cells, not screen pixels. Fetch the character and
    // attribute once per cell and the font mask once per output raster.
    // Unset foreground pixels leave the existing graphics layer intact.
    static void compositeText(Frame& frame,const DisplaySubsystem& display) {
        const TextGrid grid(display);
        if(!grid.valid() || !frame.height)return;
        const unsigned height=static_cast<unsigned>(frame.height);
        const unsigned scale=grid.width>8?2u:1u;
        const unsigned start=display.textStartAddress();
        for(unsigned row=0;row<grid.rows;++row) {
            const unsigned top=outputRow(row*grid.height,height);
            const unsigned bottom=outputRow((row+1)*grid.height,height);
            for(unsigned col=0;col<grid.columns;++col) {
                const unsigned cell=(start+2u*(row*grid.columns+col))&4095u;
                const BYTE ch=display.textByte(cell);
                const BYTE attr=display.textByte((cell+1)&4095u);
                const auto foreground=referenceColor((attr&7u)|((attr&32u)?8u:0u));
                const bool reverse=(attr&8u)!=0;
                const unsigned left=col*grid.width;
                for(unsigned y=top;y<bottom;++y) {
                    const unsigned raster=y*400u/height-row*grid.height;
                    const unsigned mask=glyphMask(display,ch,raster,grid.height,height==200);
                    auto* dest=frame.argb.data()+std::size_t(y)*640u+left;
                    for(unsigned x=0;x<grid.width;++x) {
                        const unsigned bit=x/scale;
                        const bool ink=bit<8 && (mask&(1u<<bit));
                        if(ink!=reverse)dest[x]=foreground;
                    }
                }
            }
        }
    }

    // Draw the cursor as a clipped inversion rectangle, restricted to
    // the output rows intersecting its programmed hardware raster range.
    static void compositeCursor(Frame& frame,const DisplaySubsystem& display,
                                unsigned frameTick) {
        const auto cursor=display.textCursor();
        const TextGrid grid(display);
        if(!cursor.visible(frameTick) || !grid.valid() || !frame.height)return;
        const unsigned delta=(cursor.offset-display.textStartAddress())&4095u;
        if(delta&1u)return;
        const unsigned cell=delta/2u;
        const unsigned row=cell/grid.columns;
        if(row>=grid.rows)return;
        const unsigned height=static_cast<unsigned>(frame.height);
        const unsigned base=row*grid.height;
        const unsigned left=(cell%grid.columns)*grid.width;
        const unsigned rasters=(display.crtcRegister(9)&31u)+1u;
        for(unsigned y=outputRow(base,height);y<outputRow(base+grid.height,height);++y) {
            const unsigned first=y*400u/height-base;
            const unsigned last=std::min(grid.height-1u,first+(height==200?1u:0u));
            if(last*rasters/grid.height<cursor.first ||
               first*rasters/grid.height>cursor.last)continue;
            auto* dest=frame.argb.data()+std::size_t(y)*640u+left;
            for(unsigned x=0;x<grid.width;++x)dest[x]^=0x00ffffffu;
        }
    }

    // Composite a single 8x16 ANK glyph into an indexed 640x200 frame.
    // This primitive makes no assumptions about text VRAM or cursor I/O.
    static void drawAnk(Pixels& pixels,const DisplaySubsystem& display,
                        BYTE character,std::size_t x,std::size_t y,
                        BYTE foreground,BYTE background) {
        for(std::size_t row=0;row<16 && y+row<kHeight;++row) {
            if(x>=kWidth)break;
            const auto bits=display.ankGlyphRow(character,static_cast<unsigned>(row));
            for(std::size_t bit=0;bit<8 && x+bit<kWidth;++bit)
                pixels[(y+row)*kWidth+x+bit]=
                    (bits&(0x80u>>bit))?foreground:background;
        }
    }

    // Diagnostic two-plane combination: each bit from the first 16000
    // bytes contributes bit 0, and each corresponding bit at +0x4000
    // contributes bit 1. This is not yet a confirmed FM-11 color mode.
    static Pixels decodeTwoPlanes(const DisplaySubsystem::VideoSnapshot& frame) {
        Pixels output{};
        for(std::size_t y=0;y<kHeight;++y)
            for(std::size_t x=0;x<kWidth;++x) {
                const auto pos=y*kBytesPerLine+x/8;
                const auto shift=7-(x%8);
                const auto low=(frame.vram[pos]>>shift)&1u;
                const auto high=(frame.vram[0x4000+pos]>>shift)&1u;
                output[y*kWidth+x]=static_cast<std::uint8_t>(low|(high<<1));
            }
        return output;
    }

    static Pixels decodeMonochrome(const DisplaySubsystem::VideoSnapshot& frame,
                                   std::size_t offset=0) {
        Pixels output{};
        if(offset>frame.vram.size()-kBytesPerLine*kHeight)
            return output;
        for(std::size_t y=0;y<kHeight;++y)
            for(std::size_t x=0;x<kWidth;++x) {
                const auto packed=frame.vram[offset+y*kBytesPerLine+x/8];
                output[y*kWidth+x]=static_cast<std::uint8_t>(
                    (packed>>(7-(x%8)))&1);
            }
        return output;
    }
};
