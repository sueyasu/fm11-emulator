#pragma once
#include "Usart8251.h"
#include "Fm11SerialClock.h"
#include "SerialReadiness.h"
#include <memory>
#include <chrono>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <stdexcept>
#include <string>
#include <termios.h>
#include <unistd.h>
#include <vector>
#include <cstdlib>
#include <sys/stat.h>
#include <sys/ioctl.h>

// Linux PARMRK stream, including markers split between read() calls.
// POSIX does not distinguish parity from framing errors; both bits indicate
// an unspecified bad character. FF 00 00 (BREAK or erroneous NUL) is FE.
class SerialReceiveMarkDecoder {
public:
    template<class Inject>
    void feed(unsigned char ch,Inject& inject) {
        if(state_==0) {
            if(ch==0xff)state_=1;
            else inject(ch,0);
        } else if(state_==1) {
            if(ch==0)state_=2;
            else {
                state_=0;
                inject(0xff,0);
                if(ch!=0xff)inject(ch,0);
            }
        } else {
            state_=0;
            inject(ch,ch==0?0x20:0x28);
        }
    }
private:
    unsigned state_=0;
};

// Host-side serial transport, owned by the main CPU worker. It deliberately
// does not advance virtual 8251A bit clocks: Linux UART handles real wire
// timing; the separate guest TX clock prevents unbounded send-ahead.
class SerialBackend {
public:
    explicit SerialBackend(const std::string& endpoint,unsigned baudDip=0,
                           bool rtscts=false,
                           bool requireCarrierAndDsr=false):endpoint_(endpoint),
                           baudDip_(baudDip),
                           rtscts_(rtscts),requireCarrierAndDsr_(requireCarrierAndDsr) {
        if(endpoint_=="none")return;
        if(endpoint_=="pty") {
            fd_=posix_openpt(O_RDWR|O_NOCTTY|O_NONBLOCK);
            if(fd_<0 || grantpt(fd_)!=0 || unlockpt(fd_)!=0)
                throw std::runtime_error(error("cannot create serial PTY"));
            const char* name=ptsname(fd_);
            if(!name)throw std::runtime_error(error("cannot resolve serial PTY"));
            label_=name;
            peer_=open(label_.c_str(),O_RDWR|O_NOCTTY|O_NONBLOCK);
            if(peer_<0)throw std::runtime_error(error("cannot open PTY slave"));
            termios raw{};
            if(tcgetattr(peer_,&raw)==0) {
                cfmakeraw(&raw);
                if(tcsetattr(peer_,TCSANOW,&raw)!=0)
                    throw std::runtime_error(error("cannot set PTY raw mode"));
            }
        } else {
            if(!Fm11SerialClock::asyncClockHz(baudDip_))
                throw std::runtime_error("undefined DIP baud for physical serial port");
            struct stat st{};
            if(stat(endpoint_.c_str(),&st)!=0 || !S_ISCHR(st.st_mode))
                throw std::runtime_error("serial device is not a character device: "+endpoint_);
            fd_=open(endpoint_.c_str(),O_RDWR|O_NOCTTY|O_NONBLOCK);
            if(fd_<0)throw std::runtime_error(error("cannot open serial device"));
            if(tcgetattr(fd_,&original_)!=0)
                throw std::runtime_error(error("serial device does not support termios"));
            savedTermios_=true;
            label_=endpoint_;
            configure(0x4e); // 8N1 before guest supplies a mode word
        }
    }
    SerialBackend(const SerialBackend&)=delete;
    SerialBackend& operator=(const SerialBackend&)=delete;
    ~SerialBackend() {
        readiness_.reset(); // join before closing endpoint
        if(lastBreak_ && fd_>=0)ioctl(fd_,TIOCCBRK);
        if(savedTermios_ && fd_>=0)tcsetattr(fd_,TCSANOW,&original_);
        if(peer_>=0)close(peer_);
        if(fd_>=0)close(fd_);
    }
    const std::string& label() const {return label_;}
    bool enabled() const {return fd_>=0;}
    bool physical() const {return endpoint_!="pty" && endpoint_!="none";}
    // Apply/Reset constructs a replacement before destroying the previous
    // backend so a failed configuration can roll back. termios belongs
    // to the TTY, not its FD: if both FDs refer to the same device, the
    // old destructor must not undo the new mode. Preserve the baseline
    // from the first open for eventual restoration on the final close.
    // Call only after the replacement has been successfully configured,
    // as the last step of the configuration transaction.
    void inheritTermiosRestoreFrom(SerialBackend& previous) {
        if(this==&previous || !savedTermios_ || !previous.savedTermios_)return;
        struct stat current{},old{};
        if(fstat(fd_,&current)!=0 || fstat(previous.fd_,&old)!=0)
            throw std::runtime_error(error("cannot identify serial device during replacement"));
        // Compare device identity, not the path (e.g. /dev/serial/by-id).
        if(current.st_rdev!=old.st_rdev)return;
        original_=previous.original_;
        previous.savedTermios_=false;
    }
    void startReadiness(std::function<void()> wake) {
        if(enabled() && !readiness_) {
            readiness_=std::make_unique<SerialReadiness>(fd_,std::move(wake));
            readiness_->arm(false);
        }
    }
    // Physical modem pins still require a bounded ioctl fallback. PTY
    // has no modem polling requirement. Back off on persistent hangup.
    bool needsService(bool outputReady,bool controlChanged) const {
        if(!enabled())return false;
        if(!readiness_)return true;
        const auto now=std::chrono::steady_clock::now();
        return outputReady || controlChanged ||
               (readiness_->ready() && now>=retryAfter_) ||
               (physical() && now>=nextModemPoll_) ||
               (retryAfter_!=Clock::time_point{} && now>=retryAfter_);
    }
    bool wantsModemPoll() const {return physical();}
    bool waitingForRetry() const {return retryAfter_!=Clock::time_point{};}
    void beginService() {
        if(readiness_)readiness_->consume();
        nextModemPoll_=Clock::now()+std::chrono::milliseconds(1);
        retryAfter_=Clock::time_point{};
    }
    void endService() {
        if(!readiness_)return;
        // A disconnected physical endpoint raises persistent HUP/ERR.
        // Recheck at a bounded interval rather than rearming immediately.
        pollfd status{fd_,0,0};
        if(poll(&status,1,0)>0 && (status.revents&(POLLHUP|POLLERR|POLLNVAL)))
            retryAfter_=Clock::now()+std::chrono::milliseconds(20);
        if(retryAfter_==Clock::time_point{})
            readiness_->arm(!pending_.empty() && (!physical() || ctsAllowed_));
    }
    // POSIX CS5+CSTOPB means 1.5 stop bits, CS6..CS8+CSTOPB
    // means 2 stop bits. The 8251A encodes 1, 1.5, 2 as 01/10/11.
    static bool stopBitsRepresentable(unsigned mode) {
        const unsigned stops=(mode>>6)&3;
        const unsigned bits=5+((mode>>2)&3);
        return stops==1 || (stops==2 && bits==5) ||
               (stops==3 && bits!=5);
    }
    // Host-independent mode-to-termios translation. PTY drivers may ignore
    // CS5..CS7 and PARENB, so verify these flags without relying on PTY
    // tcgetattr() to echo them back.
    static tcflag_t lineControlFlags(unsigned mode) {
        if((mode&0x03)==0)
            throw std::runtime_error("synchronous USART mode unsupported by termios");
        if(!stopBitsRepresentable(mode))
            throw std::runtime_error("unrepresentable 8251A stop-bit format");
        const unsigned word=5+((mode>>2)&3);
        tcflag_t flags=word==5?CS5:word==6?CS6:word==7?CS7:CS8;
        if(mode&0x10) {
            flags|=PARENB;
            if(!(mode&0x20))flags|=PARODD;
        }
        if(((mode>>6)&3)!=1)flags|=CSTOPB;
        return flags;
    }
    // Called by the CPU owner immediately before servicing host I/O.
    // TIOCMGET supplies live CTS/DSR/CD levels. TIOCMSET changes only the
    // two output bits; hardware input pins must never be overwritten.
    void synchronize(Usart8251& uart) {
        if(!physical())return;
        if(uart.phase()==Usart8251::ControlPhase::Command &&
           static_cast<int>(uart.mode())!=lastMode_)
            configure(uart.mode());
        synchronizeModem(uart);
        synchronizeBreak(uart);
    }
    template<class Take,class Inject>
    void service(Take take,Inject inject) {
        if(fd_<0)return;
        unsigned char c=0;
        // On a physical endpoint, never build another large queue in
        // front of the kernel. If write() stalls, leave subsequent completed
        // frames in the USART so guest TXRDY remains deasserted.
        while((!physical() || pending_.empty()) && take(c))pending_.push_back(c);
        // Hold queued physical UART bytes while CTS is deasserted.
        // The hardware driver remains responsible for bit timing.
        if(!pending_.empty() && (!physical() || ctsAllowed_)) {
            const auto n=write(fd_,pending_.data(),pending_.size());
            if(n>0)pending_.erase(pending_.begin(),pending_.begin()+n);
            else if(n<0 && endpoint_=="pty" && errno==EIO)
                retryAfter_=Clock::now()+std::chrono::milliseconds(20);
            else if(n<0 && errno!=EAGAIN && errno!=EWOULDBLOCK && errno!=EINTR &&
                    !(endpoint_=="pty" && errno==EIO))
                throw std::runtime_error(error("serial write failed"));
        }
        unsigned char bytes[256];
        for(;;) {
            const auto n=read(fd_,bytes,sizeof(bytes));
            if(n>0)for(ssize_t i=0;i<n;++i) {
                if(physical())decoder_.feed(bytes[i],inject);
                else inject(bytes[i],0);
            }
            else if(n<0 && errno==EINTR)continue;
            else if(n==0 || (n<0 && endpoint_=="pty" && errno==EIO)) {
                // A physical nonblocking termios read may also return 0
                // normally (VMIN=0); retry is safe and bounded.
                if(!physical())retryAfter_=Clock::now()+std::chrono::milliseconds(20);
                break;
            }
            else if(n<0 && errno!=EAGAIN && errno!=EWOULDBLOCK &&
                    !(endpoint_=="pty" && errno==EIO))
                throw std::runtime_error(error("serial read failed"));
            else break;
        }
    }
private:
    static bool unsupportedModemIoctl(int code) {
        return code==ENOTTY || code==EINVAL || code==ENOSYS ||
               code==EOPNOTSUPP;
    }
    void synchronizeBreak(Usart8251& uart) {
        const bool requested=uart.sendingBreak();
        if(!breakSupported_ || requested==lastBreak_)return;
        if(ioctl(fd_,requested?TIOCSBRK:TIOCCBRK)!=0) {
            if(unsupportedModemIoctl(errno)) {
                breakSupported_=false;
                return;
            }
            throw std::runtime_error(error("cannot change serial BREAK"));
        }
        lastBreak_=requested;
    }
    void synchronizeModem(Usart8251& uart) {
        if(!modemSupported_)return;
        int pins=0;
        if(ioctl(fd_,TIOCMGET,&pins)!=0) {
            if(unsupportedModemIoctl(errno)) {
                if(requireCarrierAndDsr_)
                    throw std::runtime_error(
                        "serial_cd=cd_dsr requires readable modem inputs (TIOCMGET)");
                modemSupported_=false;
                // Leave CTS/DSR asserted as the existing virtual default
                // for adapters without modem-pin support.
                ctsAllowed_=true;
                uart.setModemInputs(true,true,true);
                return;
            }
            throw std::runtime_error(error("cannot query serial modem lines"));
        }
        // Read the physical inputs before making any changes to DTR/RTS.
        // In a three-wire connection CTS may be permanently low despite
        // usable TX/RX. Enable CTS gating only when explicitly requested.
        ctsAllowed_=!rtscts_ || (pins&TIOCM_CTS)!=0;
        uart.setModemInputs(ctsAllowed_,
                            (pins&TIOCM_DSR)!=0,
                            (pins&TIOCM_CAR)!=0);
        const int desired=(uart.dtr()?TIOCM_DTR:0) |
                          (uart.rts()?TIOCM_RTS:0);
        const int existing=pins&(TIOCM_DTR|TIOCM_RTS);
        if(desired==existing)return;
        // TIOCMBIS/TIOCMBIC preserve unrelated modem outputs and inputs.
        int setBits=desired&~existing;
        int clearBits=existing&~desired;
        if(setBits && ioctl(fd_,TIOCMBIS,&setBits)!=0) {
            if(unsupportedModemIoctl(errno)) {
                modemSupported_=false;
                ctsAllowed_=true;
                uart.setModemInputs(true,true,true);
                return;
            }
            throw std::runtime_error(error("cannot assert DTR/RTS"));
        }
        if(clearBits && ioctl(fd_,TIOCMBIC,&clearBits)!=0) {
            if(unsupportedModemIoctl(errno)) {
                modemSupported_=false;
                ctsAllowed_=true;
                uart.setModemInputs(true,true,true);
                return;
            }
            throw std::runtime_error(error("cannot deassert DTR/RTS"));
        }
    }
    std::string error(const std::string& what) const {
        return what+": "+std::strerror(errno);
    }
    static speed_t termiosBaud(unsigned baud) {
        switch(baud) {
        case 75:return B75; case 150:return B150; case 300:return B300;
        case 600:return B600; case 1200:return B1200; case 2400:return B2400;
        case 4800:return B4800; case 9600:return B9600;
        case 19200:return B19200; case 38400:return B38400;
        default:throw std::runtime_error("unsupported physical serial baud: "+std::to_string(baud));
        }
    }
    void configure(unsigned mode) {
        if(!physical())return;
        const tcflag_t lineFlags=lineControlFlags(mode);
        termios t{};
        if(tcgetattr(fd_,&t)!=0)throw std::runtime_error(error("tcgetattr failed"));
        cfmakeraw(&t);
        // Keep every valid byte (including FF) and report corrupted
        // characters/BREAK through in-band POSIX error markers.
        t.c_iflag|=INPCK|PARMRK;
        t.c_iflag&=~(IGNPAR|IGNBRK|BRKINT|ISTRIP|IXON|IXOFF|IXANY);
        t.c_cflag=static_cast<tcflag_t>(t.c_cflag&~(CSIZE|PARENB|PARODD|CSTOPB));
        t.c_cflag|=lineFlags;
        t.c_cflag&=~CRTSCTS;
        t.c_cflag|=CLOCAL|CREAD;
        t.c_cc[VMIN]=0;t.c_cc[VTIME]=0;
        const unsigned lineBaud=Fm11SerialClock::asyncLineBaud(baudDip_,mode);
        if(!lineBaud)throw std::runtime_error("undefined DIP/8251 async baud");
        const auto speed=termiosBaud(lineBaud);
        if(cfsetispeed(&t,speed)!=0 || cfsetospeed(&t,speed)!=0 ||
           tcsetattr(fd_,TCSANOW,&t)!=0)
            throw std::runtime_error(error("cannot apply serial line parameters"));
        lastMode_=static_cast<int>(mode);
    }
    std::string endpoint_,label_;
    unsigned baudDip_=0;
    int fd_=-1,peer_=-1,lastMode_=-1;
    bool savedTermios_=false;
    bool modemSupported_=true;
    bool breakSupported_=true,lastBreak_=false;
    SerialReceiveMarkDecoder decoder_;
    bool ctsAllowed_=true;
    bool rtscts_=false;
    bool requireCarrierAndDsr_=false;
    termios original_{};
    using Clock=std::chrono::steady_clock;
    Clock::time_point nextModemPoll_{},retryAfter_{};
    std::unique_ptr<SerialReadiness> readiness_;
    std::vector<unsigned char> pending_;
};
