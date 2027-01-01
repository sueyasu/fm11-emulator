#include "MachineConfig.h"
#include "SerialBackend.h"
#include <fstream>
#include <initializer_list>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <condition_variable>
#include <chrono>
#include <mutex>

int main() {
    SerialReceiveMarkDecoder decoder;
    std::vector<std::pair<unsigned char,unsigned char>> decoded;
    auto store=[&](unsigned char ch,unsigned char err){decoded.emplace_back(ch,err);};
    for(unsigned char ch:{0x41,0xff,0xff,0xff,0x00,0x42,0xff,0x00,0x00,0x43})
        decoder.feed(ch,store);
    if(decoded!=decltype(decoded){{0x41,0},{0xff,0},{0x42,0x28},{0,0x20},{0x43,0}})return 58;
    const char* file="fm11-serial-backend-regression.conf";
    struct Cleanup {const char* path;~Cleanup(){std::remove(path);}} cleanup{file};
    for(const std::string endpoint:{"pty","none","/dev/ttyUSB0"}) {
        {std::ofstream out(file);out<<"[serial]\nserial0 = "<<endpoint<<"\n";}
        if(parseMachineConfigFile(file).serial0!=endpoint)return 1;
    }
    for(const std::string endpoint:{"","ttyUSB0","/tmp/tty","/dev/"}) {
        {std::ofstream out(file);out<<"[serial]\nserial0 = "<<endpoint<<"\n";}
        try {(void)parseMachineConfigFile(file);return 2;}
        catch(const std::runtime_error&) {}
    }
    if(MachineConfig{}.serial0!="pty" || MachineConfig{}.serialRtsCts)return 3;
    for(const std::string setting:{"none","rtscts"}) {
        {std::ofstream out(file);out<<"[serial]\nflow_control = "<<setting<<"\n";}
        if(parseMachineConfigFile(file).serialRtsCts!=(setting=="rtscts"))return 20;
    }
    {std::ofstream out(file);out<<"[serial]\nflow_control = invalid\n";}
    try {(void)parseMachineConfigFile(file);return 21;}
    catch(const std::runtime_error&) {}
    // DIP SW2 affects RxRDY/receive IRQ; the physical DSR status
    // bit remains an independent reflection of the modem pin.
    Usart8251 dipUart;
    dipUart.reset();
    dipUart.requireCarrierAndDsr(true);
    dipUart.writeCommand(0x4e);
    dipUart.writeCommand(0x05);
    dipUart.receive('A');
    dipUart.setModemInputs(true,true,false);
    if(dipUart.rxReady() || (dipUart.status()&2))return 28;
    dipUart.setModemInputs(true,false,true);
    if(dipUart.rxReady() || (dipUart.status()&0x82))return 29;
    dipUart.setModemInputs(true,true,true);
    if(!dipUart.rxReady() || dipUart.readData()!='A')return 30;
    dipUart.writeCommand(0x40);
    dipUart.writeCommand(0x4e);
    dipUart.writeCommand(0x05);
    if(!dipUart.carrierAndDsrRequired())return 31;
    SerialBackend none("none");
    Usart8251 virtualUart;
    virtualUart.reset();
    virtualUart.writeCommand(0x4e);
    virtualUart.writeCommand(0x22);
    none.synchronize(virtualUart);
    if(!virtualUart.cts() || !virtualUart.dsr() || !virtualUart.dtr() ||
       !virtualUart.rts())return 7;
    if(none.enabled())return 4;
    std::mutex readyMutex;
    std::condition_variable readyCv;
    unsigned wakes=0;
    SerialBackend pty("pty");
    if(!pty.enabled() || pty.physical() ||
       pty.label().compare(0,9,"/dev/pts/")!=0)return 5;
    pty.synchronize(virtualUart);
    if(!virtualUart.cts() || !virtualUart.dsr())return 8;
    Usart8251 uart;
    uart.reset();uart.writeCommand(0x4e);uart.writeCommand(0x05);
    uart.writeData('A');uart.writeData('B');
    pty.service(
        [&](unsigned char& ch){BYTE b=0;if(!uart.takeOutput(b))return false;ch=b;return true;},
        [&](unsigned char ch,unsigned char errors){uart.receive(ch,errors);});
    if(!uart.txReady())return 6;
    // Readiness thread never reads the host endpoint itself. A PTY byte
    // wakes the owner, which drains input and rearms the one-shot watch.
    pty.startReadiness([&] {std::lock_guard<std::mutex> lock(readyMutex);++wakes;readyCv.notify_all();});
    const int peer=open(pty.label().c_str(),O_RDWR|O_NOCTTY|O_NONBLOCK);
    if(peer<0)return 37;
    const auto service=[&] {
        pty.beginService();
        pty.service([&](unsigned char& ch){return uart.takeOutput(ch);},
                    [&](unsigned char ch,unsigned char errors){uart.receive(ch,errors);});
        pty.endService();
    };
    service();
    for(unsigned char ch:{'X','Y'}) {
        unsigned previous;
        {std::lock_guard<std::mutex> lock(readyMutex);previous=wakes;}
        if(write(peer,&ch,1)!=1)return 38;
        {std::unique_lock<std::mutex> lock(readyMutex);
         if(!readyCv.wait_for(lock,std::chrono::seconds(2),[&]{return wakes>previous;}))return 39;}
        if(!pty.needsService(false,false))return 40;
        service();
        if(!uart.rxReady() || uart.readData()!=ch)return 41;
    }
    close(peer);
    // Clocked completion must wake even when TxRDY IRQ does not change.
    Usart8251 clocked;
    unsigned txWakes=0;
    clocked.setHostOutputObserver([&]{++txWakes;});
    clocked.setBaudRate(9600);
    clocked.writeCommand(0x4e);clocked.writeCommand(0x05);
    clocked.writeData('T');
    if(clocked.hostOutputReady() || txWakes)return 42;
    clocked.advanceNanoseconds(2000000);
    if(!clocked.hostOutputReady() || txWakes!=1)return 43;
    BYTE completed=0;
    if(!clocked.takeOutput(completed) || completed!='T' || clocked.hostOutputReady())return 44;
    clocked.setHostOutputObserver({});
    // Validate 8251A/termios stop-bit encodings independently of a driver.
    if(!SerialBackend::stopBitsRepresentable(0x4e) ||
       !SerialBackend::stopBitsRepresentable(0xce) ||
       !SerialBackend::stopBitsRepresentable(0x82) || // 5-bit 1.5 stop
       SerialBackend::stopBitsRepresentable(0x8e) || // 8-bit 1.5 stop
       SerialBackend::stopBitsRepresentable(0xc2) || // 5-bit 2 stops
       SerialBackend::stopBitsRepresentable(0x0e))return 9;

    // Validate all representable asynchronous framing translations before
    // testing the host driver. PTY drivers may silently clear PARENB/CS7.
    struct Framing {unsigned mode;tcflag_t size;bool parity,odd,twoStops;};
    for(const Framing f:std::initializer_list<Framing>{
        {0x4e,CS8,false,false,false}, // 8N1
        {0xce,CS8,false,false,true},  // 8N2
        {0x7a,CS7,true,false,false},  // 7E1
        {0x5a,CS7,true,true,false},   // 7O1
        {0x7e,CS8,true,false,false},  // 8E1
        {0x82,CS5,false,false,true},  // 5-bit 1.5 stops (POSIX CS5+CSTOPB)
    }) {
        const auto flags=SerialBackend::lineControlFlags(f.mode);
        if((flags&CSIZE)!=f.size || !!(flags&PARENB)!=f.parity ||
           !!(flags&PARODD)!=f.odd || !!(flags&CSTOPB)!=f.twoStops)
            return 22;
    }
    for(const unsigned mode:{0x00u,0x0eu,0x8eu,0xc2u}) {
        try {(void)SerialBackend::lineControlFlags(mode);return 23;}
        catch(const std::runtime_error&) {}
    }
    // Verify both 8251 divider columns through the physical TTY path.
    // The initial mode is x16; a guest internal reset and mode word
    // must reconfigure both termios speeds, without changing DIP.
    struct BaudCase {unsigned dip;speed_t speed64,speed16;};
    for(const BaudCase rate:std::initializer_list<BaudCase>{
        {8u,B75,B300},{9u,B150,B600},{0u,B300,B1200},{1u,B600,B2400},
        {2u,B1200,B4800},{3u,B2400,B9600},{4u,B4800,B19200},
        {5u,B9600,B38400} // x16 is derived, not a documented switch rate
    }) {
        const int m=posix_openpt(O_RDWR|O_NOCTTY|O_NONBLOCK);
        if(m<0 || grantpt(m)!=0 || unlockpt(m)!=0)return 24;
        const char* path=ptsname(m);
        if(!path)return 25;
        {
            SerialBackend backend(path,rate.dip);
            const int fd=open(path,O_RDWR|O_NOCTTY|O_NONBLOCK);
            if(fd<0)return 26;
            auto valid=[&](speed_t speed) {
                termios t{};
                return tcgetattr(fd,&t)==0 &&
                       cfgetispeed(&t)==speed && cfgetospeed(&t)==speed;
            };
            if(!valid(rate.speed16))return 27;
            Usart8251 guest;
            guest.reset();guest.writeCommand(0x4f);guest.writeCommand(0x05);
            backend.synchronize(guest);
            if(!valid(rate.speed64))return 35;
            guest.writeCommand(0x40);
            guest.writeCommand(0x4e);guest.writeCommand(0x05);
            backend.synchronize(guest);
            if(!valid(rate.speed16))return 36;
            close(fd);
        }
        close(m);
    }
    // Apply + Reset opens the replacement BEFORE destroying the old
    // endpoint. Linux termios is shared by both descriptors.
    // Reproduce 19200 -> 9600 -> 4800 -> 19200 on a single device.
    // Also verify rollback and eventual restoration of the original
    // settings, not the previous emulator baud rate.
    {
        const int m=posix_openpt(O_RDWR|O_NOCTTY|O_NONBLOCK);
        if(m<0 || grantpt(m)!=0 || unlockpt(m)!=0)return 45;
        const char* path=ptsname(m);
        if(!path)return 46;
        const std::string device=path;
        const int fd=open(device.c_str(),O_RDWR|O_NOCTTY|O_NONBLOCK);
        if(fd<0)return 47;
        termios baseline{};
        if(tcgetattr(fd,&baseline)!=0)return 48;
        baseline.c_lflag|=ICANON|ECHO;
        if(cfsetispeed(&baseline,B2400)!=0 ||
           cfsetospeed(&baseline,B2400)!=0 ||
           tcsetattr(fd,TCSANOW,&baseline)!=0 ||
           tcgetattr(fd,&baseline)!=0)return 49;
        auto speedIs=[&](speed_t speed) {
            termios actual{};
            return tcgetattr(fd,&actual)==0 &&
                   cfgetispeed(&actual)==speed && cfgetospeed(&actual)==speed;
        };
        auto active=std::make_unique<SerialBackend>(device,4);
        if(!speedIs(B19200))return 50;
        // A configuration that is not committed restores the active
        // settings when the replacement is destroyed.
        {
            SerialBackend rejected(device,3);
            if(!speedIs(B9600))return 51;
        }
        if(!speedIs(B19200))return 52;
        for(const BaudCase rate:std::initializer_list<BaudCase>{
            {3,B2400,B9600},{2,B1200,B4800},{4,B4800,B19200}
        }) {
            // Alternate spelling of the same device must also transfer
            // ownership (not just a string comparison of the endpoint).
            const auto endpoint=rate.dip==2?
                std::string("/dev/pts/../pts/")+device.substr(device.rfind('/')+1):device;
            auto replacement=std::make_unique<SerialBackend>(endpoint,rate.dip);
            if(!speedIs(rate.speed16))return 53;
            replacement->inheritTermiosRestoreFrom(*active);
            active.reset(); // old destructor must not change the baud
            if(!speedIs(rate.speed16))return 54;
            // A guest reset to its initial x16 mode must leave it correct.
            Usart8251 guest;
            guest.reset();guest.writeCommand(0x4e);guest.writeCommand(0x05);
            replacement->synchronize(guest);
            if(!speedIs(rate.speed16))return 55;
            active=std::move(replacement);
        }
        // A different TTY must not inherit this device's baseline.
        {
            SerialBackend other(pty.label(),2);
            other.inheritTermiosRestoreFrom(*active);
            active.reset();
            if(!speedIs(B2400))return 56;
        }
        termios actual{};
        if(tcgetattr(fd,&actual)!=0 ||
           actual.c_iflag!=baseline.c_iflag ||
           actual.c_oflag!=baseline.c_oflag ||
           actual.c_cflag!=baseline.c_cflag ||
           actual.c_lflag!=baseline.c_lflag ||
           std::memcmp(actual.c_cc,baseline.c_cc,sizeof(actual.c_cc))!=0)
            return 57;
        close(fd);close(m);
    }
    // Exercise the /dev/... branch against a PTY slave (no USB device).
    const int master=posix_openpt(O_RDWR|O_NOCTTY|O_NONBLOCK);
    if(master<0 || grantpt(master)!=0 || unlockpt(master)!=0)return 10;
    const char* slave=ptsname(master);
    if(!slave)return 11;
    const std::string slaveName=slave;
    {
        SerialBackend physical(slaveName,4); // Communication SW4..8 = 00100
        if(!physical.enabled() || !physical.physical())return 12;
        const int verify=open(slaveName.c_str(),O_RDWR|O_NOCTTY|O_NONBLOCK);
        if(verify<0)return 13;
        termios actual{};
        if(tcgetattr(verify,&actual)!=0 || cfgetospeed(&actual)!=B19200 ||
           (actual.c_cflag&CSIZE)!=CS8 || (actual.c_cflag&CSTOPB))return 14;
        Usart8251 guest;
        guest.reset();
        guest.writeCommand(0xce); // asynchronous 8N2
        guest.writeCommand(0x27);
        physical.synchronize(guest);
        if(tcgetattr(verify,&actual)!=0 || cfgetospeed(&actual)!=B19200 ||
           !(actual.c_cflag&CSTOPB))return 15;
        guest.writeCommand(0x40);
        guest.writeCommand(0x4e); // reset then asynchronous 8N1
        guest.writeCommand(0x27);
        physical.synchronize(guest);
        if(tcgetattr(verify,&actual)!=0 || (actual.c_cflag&CSTOPB))return 16;
        guest.writeData('K');
        auto tx=[&](unsigned char& ch) {
            BYTE value=0;
            if(!guest.takeOutput(value))return false;
            ch=value;return true;
        };
        auto rx=[&](unsigned char ch,unsigned char errors) {guest.receive(ch,errors);};
        physical.service(tx,rx);
        unsigned char received=0;
        if(read(master,&received,1)!=1 || received!='K')return 17;
        const unsigned char answer[]={'M',0xff,0x00,0x11,0x13};
        if((actual.c_iflag&(INPCK|PARMRK))!=(INPCK|PARMRK) ||
           (actual.c_iflag&(IGNPAR|IGNBRK|BRKINT|ISTRIP|IXON|IXOFF)))return 59;
        if(write(master,answer,sizeof(answer))!=sizeof(answer))return 18;
        physical.service(tx,rx);
        for(unsigned char ch:answer)
            if(!guest.rxReady() || (guest.status()&0x38) || guest.readData()!=ch)return 19;
        if(guest.rxReady())return 60;
        // A physical service never drains the whole USART into a
        // second unbounded queue. Subsequent bytes remain available
        // to the paced guest transmitter until the next service.
        guest.writeData('1');guest.writeData('2');guest.writeData('3');
        for(unsigned char expected:{'1','2','3'}) {
            physical.service(tx,rx);
            if(read(master,&received,1)!=1 || received!=expected)return 61;
            if(read(master,&received,1)!=-1 || (errno!=EAGAIN && errno!=EWOULDBLOCK))return 62;
            if(guest.hostOutputReady()!=(expected!='3'))return 63;
        }
        guest.writeCommand(0x2f);
        physical.synchronize(guest);
        guest.writeCommand(0x27);
        physical.synchronize(guest);
        close(verify);
    }
    close(master);
    return 0;
}
