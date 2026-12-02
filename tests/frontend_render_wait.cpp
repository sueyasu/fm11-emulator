#include "TextureRowCache.h"
#include "FrontendWait.h"
#include <array>
#include <chrono>
#include <cstring>
#include <iostream>
#include <vector>

int main() {
    using Cache=TextureRowCache<4,20>;
    Cache cache;
    Cache::Bytes bytes{},gpu{};
    std::vector<std::array<std::size_t,2>> calls;
    auto upload=[&](std::size_t first,std::size_t count,
                    std::size_t width,const std::uint8_t* data) {
        calls.push_back({first,count});
        std::memcpy(gpu.data()+first*width,data,count*width);
    };
    auto update=[&] {calls.clear();cache.update(bytes,upload);return gpu==bytes;};
    if(!update() || calls.size()!=1 || calls[0]!=std::array<std::size_t,2>{0,20})return 1;
    if(!update() || !calls.empty())return 2;
    bytes[4]=1;bytes[8]=2;bytes[19*4+3]=3;
    if(!update() || calls.size()!=2 ||
       calls[0]!=std::array<std::size_t,2>{1,2} ||
       calls[1]!=std::array<std::size_t,2>{19,1})return 3;
    if(!update() || !calls.empty())return 4;
    for(std::size_t i=0;i<20;i+=2)bytes[i*4]^=0xff;
    if(!update() || calls.size()!=1 || calls[0]!=std::array<std::size_t,2>{0,20})return 5;
    bytes.fill(0);
    if(!update() || !calls.size())return 6;
    if(!update() || !calls.empty())return 7;
    using namespace std::chrono;
    if(frontendWaitMilliseconds(milliseconds(-1),false)!=0 ||
       frontendWaitMilliseconds(milliseconds(0),false)!=0 ||
       frontendWaitMilliseconds(microseconds(1),false)!=1 ||
       frontendWaitMilliseconds(microseconds(1500),false)!=2 ||
       frontendWaitMilliseconds(milliseconds(32),false)!=32 ||
       frontendWaitMilliseconds(milliseconds(40),false)!=32 ||
       frontendWaitMilliseconds(milliseconds(32),true)!=8 ||
       frontendWaitMilliseconds(milliseconds(3),true)!=3)return 8;
    std::cout<<"PASS: texture row deltas and bounded frontend event wait\n";
}
