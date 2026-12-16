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
    if(exists && !(st.st_mode&0222))throw std::runtime_error("cassette image is write protected");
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
        if(device.wav_ && (mode==Mode::Record || mode==Mode::Auto)) {
            if(!cassette_wav::appendable(bytes) && mode==Mode::Record)
                throw std::invalid_argument("WAV append requires standard 48 kHz mono 16-bit PCM; select a new WAV path");
            if(cassette_wav::appendable(bytes))device.wavBase_=std::move(bytes);
            device.wavSavedWords_=device.words_.size();
        }
    } else if(mode!=Mode::Record && mode!=Mode::Auto) {
        throw std::runtime_error("cassette image not found: "+path);
    }
    if(mode==Mode::Record && exists) {
        // Do not 'record' into a read-only mounted image by replacing it.
        if(!(st.st_mode&0222))throw std::runtime_error("cassette image is write protected");
        int fd=::open(path.c_str(),O_WRONLY|O_CLOEXEC|O_NOFOLLOW);
        if(fd<0)ioError("cassette image is not writable");
        ::close(fd);
    }
    device.writable_=mode==Mode::Record || mode==Mode::Auto;
    if(mode==Mode::Auto && exists) {
        device.writable_=S_ISREG(st.st_mode) && (st.st_mode&0222) &&
            (!device.wav_ || !device.wavBase_.empty());
        if(device.writable_) {
            int fd=::open(path.c_str(),O_WRONLY|O_CLOEXEC|O_NOFOLLOW);
            device.writable_=fd>=0;
            if(fd>=0)::close(fd);
        }
    }
    device.path_=path;
    device.mode_=mode;
    if(mode==Mode::Record)device.position_.index=device.words_.size();
    else device.normalizePosition();
    device.rebuildRecordStarts();
    return device;
}
void CassetteDevice::normalizePosition() noexcept {
    while(position_.index<words_.size() && !(words_[position_.index]&0x7fff))
        ++position_.index;
    position_.remainingNs=position_.index<words_.size()
        ?std::uint64_t(words_[position_.index]&0x7fff)*tickNs:0;
}
bool CassetteDevice::input() const noexcept {
    return moving() && (mode_==Mode::Play || (mode_==Mode::Auto && !recording_)) && !eof() &&
        (words_[position_.index]&0x8000);
}
void CassetteDevice::setMode(Mode mode) {
    if(motor_ || dirty_)throw std::logic_error("stop and flush cassette before changing mode");
    // Record selection requires explicit writable-file validation by open().
    if((mode==Mode::Record || mode==Mode::Auto) && mode_!=mode)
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
    if(mode_==Mode::Record || mode_==Mode::Auto) {
        const auto max=std::numeric_limits<std::uint64_t>::max();
        elapsedNs_=ns>max-elapsedNs_?max:elapsedNs_+ns;
        if(recording())return;
    }
    while(!eof() && ns>=position_.remainingNs) {
        ns-=position_.remainingNs;
        ++position_.index;
        normalizePosition();
    }
    if(!eof())position_.remainingNs-=ns;
}
void CassetteDevice::appendInterval() {
    auto& words=mode_==Mode::Auto?recorded_:words_;
    const auto sum=elapsedNs_/tickNs+(elapsedNs_%tickNs+quantizationNs_)/tickNs;
    const auto remainder=(elapsedNs_%tickNs+quantizationNs_)%tickNs;
    const auto records=sum/0x7fff+(sum%0x7fff!=0);
    const auto marker=markPending_ && records?1u:0u;
    if(records+marker>maxWords-words.size())
        throw std::length_error("T77 recording exceeds image size limit");
    if(records) {
        // Reserve before mutation, including the optional zero-time marker.
        const auto needed=words.size()+static_cast<std::size_t>(records)+marker;
        if(needed>words.capacity())
            words.reserve(std::min(maxWords,std::max(needed,words.capacity()*2)));
        if(marker) {words.push_back(0);markPending_=false;}
        auto ticks=sum;
        while(ticks) {
            const auto run=std::min<std::uint64_t>(ticks,0x7fff);
            words.push_back(WORD(run|(output_?0x8000:0)));
            ticks-=run;
        }
        if(mode_!=Mode::Auto) {dirty_=true;position_={words.size(),0};}
    }
    quantizationNs_=remainder;
    elapsedNs_=0;
}
// For automatic transport the motor-start position, not the speculative
// playback cursor, is the start of the recording.
std::uint64_t CassetteDevice::ticksBefore(Position pos) const noexcept {
    std::uint64_t ticks=0;
    for(std::size_t i=0;i<pos.index;++i)ticks+=words_[i]&0x7fff;
    if(pos.index<words_.size())
        ticks+=(std::uint64_t(words_[pos.index]&0x7fff)*tickNs-pos.remainingNs)/tickNs;
    return ticks;
}
void CassetteDevice::finishAutomaticRecording() {
    if(recorded_.empty())return;
    const auto start=ticksBefore(motorStart_);
    std::uint64_t duration=0;
    for(auto w:recorded_)duration+=w&0x7fff;
    if(!duration)return;
    // Retain the tape before and after the recorded time interval.
    std::vector<WORD> result(words_.begin(),words_.begin()+motorStart_.index);
    if(motorStart_.index<words_.size()) {
        const auto w=words_[motorStart_.index];
        const auto used=(std::uint64_t(w&0x7fff)*tickNs-motorStart_.remainingNs)/tickNs;
        if(used)result.push_back(WORD(used|(w&0x8000)));
    }
    // Rewind/record seek normalizes past zero-time markers; replace them.
    while(!result.empty() && !(result.back()&0x7fff))result.pop_back();
    result.insert(result.end(),recorded_.begin(),recorded_.end());
    const auto endIndex=result.size();
    auto remaining=duration;
    auto i=motorStart_.index;
    if(i<words_.size()) {
        const auto ticks=(motorStart_.remainingNs+tickNs-1)/tickNs;
        if(remaining<ticks) {
            result.push_back(WORD((ticks-remaining)|(words_[i]&0x8000)));
            remaining=0;
        } else remaining-=ticks;
        ++i;
    }
    while(i<words_.size() && remaining) {
        const auto w=words_[i++];
        const auto ticks=std::uint64_t(w&0x7fff);
        if(remaining<ticks) {
            result.push_back(WORD((ticks-remaining)|(w&0x8000)));
            remaining=0;
        } else remaining-=ticks;
    }
    result.insert(result.end(),words_.begin()+i,words_.end());
    if(result.size()>maxWords)throw std::length_error("cassette recording exceeds image size limit");
    if(wav_) {
        wavReplaceStart_=start;
        wavReplaceEnd_=start+duration;
        wavReplacement_=std::move(recorded_);
        wavReplace_=true;
    }
    words_=std::move(result);
    position_={endIndex,0};
    normalizePosition();
    dirty_=true;
    rebuildRecordStarts();
}
void CassetteDevice::writeControl(BYTE value) {
    const bool motor=(value&2)!=0,output=(value&1)!=0;
    try {
        if(moving() && mode_==Mode::Auto && writable_ && !recording_ &&
           motor && output!=output_ && elapsedNs_ && !dirty_) {
            recording_=true;
        }
        if(moving() && recording() && (!motor || output!=output_)) {
            appendInterval();
            if(!motor && mode_==Mode::Auto)finishAutomaticRecording();
        }
    } catch(...) {motor_=false;recording_=false;elapsedNs_=0;throw;}
    if(!motor_ && motor && mounted() && (mode_==Mode::Record || mode_==Mode::Auto)) {
        elapsedNs_=0;
        quantizationNs_=tickNs/2;
        markPending_=true;
        recording_=false;
        recorded_.clear();
        motorStart_=position_;
    }
    if(!motor)recording_=false;
    motor_=motor;
    output_=output;
}
void CassetteDevice::rebuildRecordStarts() {
    recordStarts_.clear();
    if(words_.empty())return;
    // T77 zero-duration marks inserted at each recording. WAV has no
    // such marks, so detect the monitor's long 1200 Hz leader (512 cycles).
    auto add=[&](std::size_t i) {
        while(i<words_.size() && !(words_[i]&0x7fff))++i;
        if(i<words_.size() && (recordStarts_.empty() || recordStarts_.back()!=i))
            recordStarts_.push_back(i);
    };
    if(!wav_) {
        add(0);
        for(std::size_t i=0;i<words_.size();++i)
            if(words_[i]==0)add(i);
    } else {
        add(0);
        std::size_t run=0;
        for(std::size_t i=0;i<words_.size();++i) {
            const auto ticks=words_[i]&0x7fff;
            if(ticks>=38 && ticks<=55 && (!run || ((words_[i]^words_[i-1])&0x8000))) {
                if(++run==800) {
                    // include some leading margin for the initial edge
                    const auto first=i+1-run;
                    if(first>8)add(first);
                }
            } else run=0;
        }
    }
}
bool CassetteDevice::canPrevious() const noexcept {
    return !recordStarts_.empty() && (position_.index>recordStarts_.front() ||
        (position_.index==recordStarts_.front() && position_.remainingNs<
         std::uint64_t(words_[position_.index]&0x7fff)*tickNs));
}
bool CassetteDevice::canNext() const noexcept {
    return !recordStarts_.empty() && position_.index<recordStarts_.back();
}
void CassetteDevice::seekRecord(bool next) {
    auto it=std::upper_bound(recordStarts_.begin(),recordStarts_.end(),position_.index);
    if(next) {
        if(it!=recordStarts_.end())seek({*it,0});
    } else {
        it=std::lower_bound(recordStarts_.begin(),recordStarts_.end(),position_.index);
        if(it!=recordStarts_.end() && *it==position_.index && position_.remainingNs<
           std::uint64_t(words_[*it]&0x7fff)*tickNs)seek({*it,0});
        else if(it!=recordStarts_.begin())seek({*--it,0});
    }
}
void CassetteDevice::flush() {
    if(!dirty_)return;
    if(motor_)throw std::logic_error("stop cassette before flushing");
    if(wav_ && wavReplace_) {
        auto bytes=cassette_wav::encode(wavReplacement_);
        if(!wavBase_.empty())bytes=cassette_wav::replace(wavBase_,bytes,wavReplaceStart_,wavReplaceEnd_);
        saveAtomic(path_,bytes);
        wavBase_=std::move(bytes);
        wavSavedWords_=words_.size();
        wavReplace_=false;
        wavReplacement_.clear();
    } else if(wav_) {
        const std::vector<WORD> pending(words_.begin()+wavSavedWords_,words_.end());
        auto bytes=cassette_wav::encode(pending);
        if(!wavBase_.empty())bytes=cassette_wav::append(wavBase_,bytes);
        saveAtomic(path_,bytes);
        wavBase_=std::move(bytes);
        wavSavedWords_=words_.size();
    } else saveAtomic(path_,encode(words_));
    dirty_=false;
    rebuildRecordStarts();
}
