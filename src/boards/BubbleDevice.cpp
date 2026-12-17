#include "BubbleDevice.h"
#include <cerrno>
#include <fcntl.h>
#include <stdexcept>
#include <system_error>
#include <sys/stat.h>
#include <unistd.h>

namespace {
bool transferFile(int fd, bool writing, std::vector<BYTE>& data, std::size_t offset) {
    for(std::size_t pos=0;pos<data.size();) {
        const auto n=writing?::pwrite(fd,data.data()+pos,data.size()-pos,off_t(offset+pos)):
                             ::pread(fd,data.data()+pos,data.size()-pos,off_t(offset+pos));
        if(n<0 && errno==EINTR)continue;
        if(n<=0)return false;
        pos+=static_cast<std::size_t>(n);
    }
    return !writing || ::fsync(fd)==0;
}
}
BubbleDevice::~BubbleDevice(){for(auto& m:media_)if(m.fd>=0)::close(m.fd);}
bool BubbleDevice::installed() const {
    for(const auto& m:media_)if(m.fd>=0)return true;
    return false;
}
void BubbleDevice::mount(unsigned slot,const std::string& path) {
    auto& current=media_.at(slot);
    Medium next;
    if(!path.empty()) {
        next.fd=::open(path.c_str(),O_RDWR|O_CLOEXEC|O_NONBLOCK);
        next.writable=next.fd>=0;
        if(next.fd<0)next.fd=::open(path.c_str(),O_RDONLY|O_CLOEXEC|O_NONBLOCK);
        if(next.fd<0)throw std::system_error(errno,std::generic_category(),"bubble image: "+path);
        struct stat st{};
        if(::fstat(next.fd,&st)<0 || !S_ISREG(st.st_mode) || st.st_size!=capacity) {
            ::close(next.fd);
            throw std::invalid_argument("bubble image must be a regular 131072-byte file: "+path);
        }
        if(!(st.st_mode&0222))next.writable=false;
    }
    if(current.fd>=0)::close(current.fd);
    current=next;
    reset();
}
void BubbleDevice::reset() noexcept {regs_.fill(0);}
BYTE BubbleDevice::read(unsigned reg) const {
    return installed()?regs_.at(reg):0xff;
}
void BubbleDevice::finish(BYTE error) noexcept {
    regs_[3]=error;
    regs_[2]=BYTE(0x80|(error?2:0)); // completion, error; BUSY released
}
void BubbleDevice::write(unsigned reg,BYTE value,const DmaTransfer& dma) {
    if(!installed())return;
    if(reg==1)command(value,dma);
    else if(reg>=4 && reg<8)regs_[reg]=value;
}
void BubbleDevice::command(BYTE value,const DmaTransfer& dma) {
    regs_[1]=value;
    if(value==0x0f){reset();return;}
    regs_[2]=1;regs_[3]=0;
    // 41h/C1h are read commands and 42h/C2h are write commands
    // observed in the ROM/OS drivers. Both request DMA.
    const auto op=value&0x7f;
    if(op!=0x41 && op!=0x42){finish(1);return;}
    const bool writing=op==0x42;
    const unsigned page=(unsigned(regs_[4])<<8)|regs_[5];
    const unsigned count=(unsigned(regs_[6])<<8)|regs_[7];
    // Stock 8088 uses contiguous page numbers; the stock 6809 loader
    // encodes cassette number in the two highest address bits. Accept
    // both observed encodings, but reject the holes between 128 KiB units.
    const unsigned slot=page>=0x4000?page>>14:page/pagesPerCassette;
    const unsigned offset=page>=0x4000?page&0x3fff:page%pagesPerCassette;
    if(slot>=slots || !mounted(slot)){finish(2);return;}
    if(offset>=pagesPerCassette || !count || count>pagesPerCassette-offset){finish(3);return;}
    if(writing && !writable(slot)){finish(4);return;}
    std::vector<BYTE> bytes(count*pageSize);
    auto& medium=media_[slot];
    if(!writing && !transferFile(medium.fd,false,bytes,offset*pageSize)){finish(5);return;}
    if(!dma || !dma(writing,bytes)){finish(6);return;}
    if(writing && !transferFile(medium.fd,true,bytes,offset*pageSize)){finish(5);return;}
    finish();
}
