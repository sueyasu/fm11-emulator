#include "RomBootCard.h"
#include <cstdio>
#include <fstream>

int main() {
    RomBootCard card;
    std::uint8_t value=0x42;
    if(card.readIo(0xfd1f,value) || value!=0x42 || card.writeIo(0xfd1f,1))return 1;
    std::vector<std::uint8_t> image(769);
    for(std::size_t i=0;i<image.size();++i)image[i]=std::uint8_t(i^(i>>8));
    card.install(image);
    if(!card.installed() || card.claims(0xfd17) || card.claims(0xfd20))return 2;
    for(unsigned a=0xfd18;a<0xfd1f;++a) {
        if(!card.readIo(a,value) || value!=0xff || !card.writeIo(a,1))return 3;
    }
    if(!card.writeIo(0xfd1f,1))return 4;
    for(auto expected:image) {
        if(!card.readIo(0xfd1f,value) || value!=expected)return 5;
        card.writeIo(0xfd1f,0);
    }
    for(unsigned i=0;i<4;++i)
        if(!card.readIo(0xfd1f,value) || value!=0xff)return 6;
    card.writeIo(0xfd1f,1);
    if(!card.readIo(0xfd1f,value) || value!=image[0])return 7;
    card.reset();
    if(!card.readIo(0xfd1f,value) || value!=image[0])return 8;
    try {card.install(std::vector<std::uint8_t>(511));return 9;}
    catch(const std::invalid_argument&) {}
    if(!card.readIo(0xfd1f,value) || value!=image[1])return 10;
    const char* path="fm11-rom-boot-card-test.bin";
    struct Cleanup {const char* path;~Cleanup(){std::remove(path);}} cleanup{path};
    {
        std::ofstream file(path,std::ios::binary);
        if(!file.write(reinterpret_cast<const char*>(image.data()),image.size()))return 11;
    }
    card.loadFile(path);
    for(auto expected:image)
        if(!card.readIo(0xfd1f,value) || value!=expected)return 12;
    std::remove(path);
    try {card.loadFile(path);return 13;}
    catch(const std::runtime_error&) {}
    static_assert(RomBootCard::maxImageSize==65536);
    for(std::size_t size:{std::size_t(512),std::size_t(56*1024),std::size_t(64*1024)}) {
        std::vector<std::uint8_t> data(size,0x6b);
        data.front()=0x12;
        data.back()=0x34;
        card.install(data);
        for(auto expected:data)
            if(!card.readIo(0xfd1f,value) || value!=expected)return 14;
        if(!card.readIo(0xfd1f,value) || value!=0xff)return 15;
        {
            std::ofstream file(path,std::ios::binary|std::ios::trunc);
            if(!file.write(reinterpret_cast<const char*>(data.data()),data.size()))return 16;
        }
        card.loadFile(path);
        for(auto expected:data)
            if(!card.readIo(0xfd1f,value) || value!=expected)return 17;
        if(!card.readIo(0xfd1f,value) || value!=0xff)return 18;
    }
    card.reset();
    try {card.install(std::vector<std::uint8_t>(65537));return 19;}
    catch(const std::invalid_argument&) {}
    {
        std::vector<std::uint8_t> tooBig(65537);
        std::ofstream file(path,std::ios::binary|std::ios::trunc);
        if(!file.write(reinterpret_cast<const char*>(tooBig.data()),tooBig.size()))return 20;
    }
    try {card.loadFile(path);return 21;}
    catch(const std::runtime_error&) {}
    if(!card.readIo(0xfd1f,value) || value!=0x12)return 22;
    return 0;
}
