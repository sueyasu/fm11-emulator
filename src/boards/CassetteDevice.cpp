#include "CassetteDevice.h"
#include "CassetteWav.h"
#include <cctype>
#include <algorithm>
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <system_error>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>

namespace {
constexpr char header[]="XM7 TAPE IMAGE 0";
constexpr std::size_t headerSize=sizeof(header)-1;
static_assert(headerSize==16);
[[noreturn]] void ioError(const std::string& operation) {
    throw std::system_error(errno,std::generic_category(),operation);
}
// Atomic replacement in the image's own directory, never truncate the
// mounted image in place. A failed write leaves the old image untouched.
void saveAtomic(const std::string& path,const std::vector<BYTE>& bytes) {
    struct stat st{};
    const bool exists=::lstat(path.c_str(),&st)==0;
    if(!exists && errno!=ENOENT)ioError("stat cassette image");
    if(exists && !S_ISREG(st.st_mode))
        throw std::runtime_error("cassette recording requires a regular file");
    std::string pattern=path+".tmp.XXXXXX";
    std::vector<char> tmp(pattern.begin(),pattern.end());
    tmp.push_back('\0');
    int fd=::mkstemp(tmp.data());
    if(fd<0)ioError("create cassette temporary file");
    try {
        if(exists && ::fchmod(fd,st.st_mode&0777)<0)ioError("cassette chmod");
        std::size_t done=0;
        while(done<bytes.size()) {
            const auto n=::write(fd,bytes.data()+done,bytes.size()-done);
            if(n<0 && errno==EINTR)continue;
            if(n<=0)throw std::runtime_error("cassette write failed");
            done+=static_cast<std::size_t>(n);
        }
        if(::fsync(fd)<0)ioError("cassette fsync");
        const int result=::close(fd);
        fd=-1;
        if(result<0)ioError("cassette close");
        if(::rename(tmp.data(),path.c_str())<0)ioError("replace cassette image");
    } catch(...) {
        if(fd>=0)::close(fd);
        ::unlink(tmp.data());
        throw;
    }
}
}

std::vector<WORD> CassetteDevice::decode(const std::vector<BYTE>& bytes) {
    if(bytes.size()<headerSize || bytes.size()>maxImageBytes ||
       (bytes.size()-headerSize)%2 ||
       std::memcmp(bytes.data(),header,headerSize)!=0)
        throw std::invalid_argument("invalid T77 image");
    std::vector<WORD> words;
    words.reserve((bytes.size()-headerSize)/2);
    for(std::size_t i=headerSize;i<bytes.size();i+=2)
        words.push_back(WORD((unsigned(bytes[i])<<8)|bytes[i+1]));
    return words;
}
std::vector<BYTE> CassetteDevice::encode(const std::vector<WORD>& words) {
    if(words.size()>maxWords)throw std::length_error("T77 image too large");
    std::vector<BYTE> bytes(header,header+headerSize);
    bytes.reserve(headerSize+words.size()*2);
    for(WORD w:words) {
        bytes.push_back(BYTE(w>>8));
        bytes.push_back(BYTE(w));
    }
    return bytes;
}
CassetteDevice CassetteDevice::open(const std::string& path,Mode mode) {
    CassetteDevice device;
    if(path.empty()) {
        if(mode==Mode::Record)throw std::invalid_argument("record mode requires a cassette image path");
        return device;
    }
    auto ext=std::filesystem::path(path).extension().string();
    for(auto& ch:ext)ch=char(std::tolower(static_cast<unsigned char>(ch)));
    device.wav_=ext==".wav";
    struct stat st{};
    const bool exists=::lstat(path.c_str(),&st)==0;
    if(!exists && errno!=ENOENT)ioError("stat cassette image");
    if(exists) {
        if(mode==Mode::Record && !S_ISREG(st.st_mode))
            throw std::invalid_argument("record mode requires a regular cassette image");
        if(!std::filesystem::is_regular_file(path))
            throw std::invalid_argument("cassette image must be a regular file");
        std::ifstream f(path,std::ios::binary|std::ios::ate);
        if(!f)throw std::runtime_error("cannot open cassette image: "+path);
        const auto size=f.tellg();
        if(size<0 || size>static_cast<std::streamoff>(maxImageBytes))
            throw std::length_error("cassette image too large");
        std::vector<BYTE> bytes(static_cast<std::size_t>(size));
        f.seekg(0);
        if(!f.read(reinterpret_cast<char*>(bytes.data()),size))
            throw std::runtime_error("cannot read cassette image: "+path);
        device.wav_=cassette_wav::isWave(bytes);
        device.words_=device.wav_?cassette_wav::decode(bytes):decode(bytes);
        if(device.wav_ && mode==Mode::Record) {
            if(!cassette_wav::appendable(bytes))
                throw std::invalid_argument("WAV append requires standard 48 kHz mono 16-bit PCM; select a new WAV path");
            device.wavBase_=std::move(bytes);
            device.wavSavedWords_=device.words_.size();
        }
    } else if(mode!=Mode::Record) {
        throw std::runtime_error("cassette image not found: "+path);
    }
    if(mode==Mode::Record && exists) {
        // Do not 'record' into a read-only mounted image by replacing it.
        if(!(st.st_mode&0222))throw std::runtime_error("cassette image is write protected");
        int fd=::open(path.c_str(),O_WRONLY|O_CLOEXEC|O_NOFOLLOW);
        if(fd<0)ioError("cassette image is not writable");
        ::close(fd);
    }
    device.path_=path;
    device.mode_=mode;
    if(mode==Mode::Record)device.position_.index=device.words_.size();
    else device.normalizePosition();
    return device;
}
void CassetteDevice::normalizePosition() noexcept {
    while(position_.index<words_.size() && !(words_[position_.index]&0x7fff))
        ++position_.index;
    position_.remainingNs=position_.index<words_.size()
        ?std::uint64_t(words_[position_.index]&0x7fff)*tickNs:0;
}
bool CassetteDevice::input() const noexcept {
    return moving() && mode_==Mode::Play && !eof() &&
        (words_[position_.index]&0x8000);
}
void CassetteDevice::setMode(Mode mode) {
    if(motor_ || dirty_)throw std::logic_error("stop and flush cassette before changing mode");
    // Record selection requires explicit writable-file validation by open().
    if(mode==Mode::Record && mode_!=Mode::Record)
        throw std::logic_error("remount cassette in record mode");
    mode_=mode;
}
void CassetteDevice::seek(Position pos) {
    if(motor_ || dirty_ || mode_==Mode::Record)
        throw std::logic_error("cannot seek active or recording cassette");
    if(pos.index>words_.size() || (pos.index==words_.size() && pos.remainingNs))
        throw std::invalid_argument("invalid cassette position");
    if(pos.remainingNs && (pos.index==words_.size() ||
       pos.remainingNs>std::uint64_t(words_[pos.index]&0x7fff)*tickNs))
        throw std::invalid_argument("invalid cassette pulse position");
    position_=pos;
    if(!position_.remainingNs)normalizePosition();
    phase_=phaseHz_=0;
}
void CassetteDevice::advanceElapsed(std::uint64_t units,std::uint64_t hz) noexcept {
    if(!moving() || !hz || hz>1000000000ULL)return;
    // Convert with a fractional remainder, including after switching CPU
    // clock domains. Bound products before multiplication.
    if(phaseHz_!=hz) {
        if(phaseHz_)phase_=phase_*hz/phaseHz_;
        phaseHz_=hz;
    }
    const auto whole=units/hz;
    const auto frac=(units%hz)*1000000000ULL+phase_;
    const auto extra=frac/hz;
    phase_=frac%hz;
    const auto max=std::numeric_limits<std::uint64_t>::max();
    advanceNs(whole>(max-extra)/1000000000ULL?max:whole*1000000000ULL+extra);
}
void CassetteDevice::advanceNs(std::uint64_t ns) noexcept {
    if(mode_==Mode::Record) {
        const auto max=std::numeric_limits<std::uint64_t>::max();
        elapsedNs_=ns>max-elapsedNs_?max:elapsedNs_+ns;
        return;
    }
    while(!eof() && ns>=position_.remainingNs) {
        ns-=position_.remainingNs;
        ++position_.index;
        normalizePosition();
    }
    if(!eof())position_.remainingNs-=ns;
}
void CassetteDevice::appendInterval() {
    const auto sum=elapsedNs_/tickNs+(elapsedNs_%tickNs+quantizationNs_)/tickNs;
    const auto remainder=(elapsedNs_%tickNs+quantizationNs_)%tickNs;
    const auto records=sum/0x7fff+(sum%0x7fff!=0);
    const auto marker=markPending_ && records?1u:0u;
    if(records+marker>maxWords-words_.size())
        throw std::length_error("T77 recording exceeds image size limit");
    if(records) {
        // Reserve before mutation, including the optional zero-time marker.
        const auto needed=words_.size()+static_cast<std::size_t>(records)+marker;
        if(needed>words_.capacity())
            words_.reserve(std::min(maxWords,std::max(needed,words_.capacity()*2)));
        if(marker) {words_.push_back(0);markPending_=false;}
        auto ticks=sum;
        while(ticks) {
            const auto run=std::min<std::uint64_t>(ticks,0x7fff);
            words_.push_back(WORD(run|(output_?0x8000:0)));
            ticks-=run;
        }
        dirty_=true;
        position_={words_.size(),0};
    }
    quantizationNs_=remainder;
    elapsedNs_=0;
}
void CassetteDevice::writeControl(BYTE value) {
    const bool motor=(value&2)!=0,output=(value&1)!=0;
    if(moving() && mode_==Mode::Record && (!motor || output!=output_)) {
        try {appendInterval();}
        catch(...) {motor_=false;elapsedNs_=0;throw;}
    }
    if(!motor_ && motor && mounted() && mode_==Mode::Record) {
        elapsedNs_=0;
        quantizationNs_=tickNs/2; // round cumulative time to nearest T77 tick
        markPending_=true;
    }
    motor_=motor;
    output_=output;
}
void CassetteDevice::flush() {
    if(!dirty_)return;
    if(motor_)throw std::logic_error("stop cassette before flushing");
    if(wav_) {
        const std::vector<WORD> pending(words_.begin()+wavSavedWords_,words_.end());
        auto bytes=cassette_wav::encode(pending);
        if(!wavBase_.empty())bytes=cassette_wav::append(wavBase_,bytes);
        saveAtomic(path_,bytes);
        wavBase_=std::move(bytes);
        wavSavedWords_=words_.size();
    } else saveAtomic(path_,encode(words_));
    dirty_=false;
}
