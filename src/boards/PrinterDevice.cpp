#include "PrinterDevice.h"
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <stdexcept>
#include <system_error>
#include <sys/stat.h>
#include <unistd.h>

PrinterDevice::~PrinterDevice() {if(fd_>=0)::close(fd_);}

void PrinterDevice::attach(const std::string& path,OpenMode mode) {
    int next=-1;
    std::uint64_t nextBytes=0;
    if(!path.empty()) {
        // Exclusive creation is deliberately not truncation: a mistaken
        // file selection must never destroy an existing capture.
        const int flags=O_WRONLY|O_CREAT|O_APPEND|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK |
            (mode==OpenMode::CreateNew?O_EXCL:0);
        next=::open(path.c_str(),flags,0666);
        if(next<0)throw std::system_error(errno,std::generic_category(),"printer output: "+path);
        struct stat st{};
        if(::fstat(next,&st)<0) {
            const int error=errno;
            ::close(next);
            throw std::system_error(error,std::generic_category(),"printer output: "+path);
        }
        if(!S_ISREG(st.st_mode)) {
            ::close(next);
            throw std::invalid_argument("printer output is not a regular file: "+path);
        }
        nextBytes=static_cast<std::uint64_t>(st.st_size);
    }
    if(fd_>=0)::close(fd_);
    fd_=next;
    bytes_=nextBytes;
    failed_=false;
    // A host-side exchange is not a guest-side reset. Preserve the data
    // latch, STROBE level and any previously pending completion IRQ.
    // A falling edge after the exchange goes to the new destination.
}
void PrinterDevice::reset() noexcept {
    data_=0;
    strobe_=false;
    irq_=false;
}
void PrinterDevice::writeControl(std::uint8_t value) noexcept {
    const bool next=(value&0x40)!=0;
    const bool falling=strobe_ && !next;
    strobe_=next;
    if(!falling || fd_<0 || failed_)return;
    ssize_t count;
    do {count=::write(fd_,&data_,1);} while(count<0 && errno==EINTR);
    if(count==1) {++bytes_;irq_=true;}
    else {
        failed_=true;
        std::fprintf(stderr,"fm11: printer output write failed (errno=%d)\n",count<0?errno:EIO);
    }
}
