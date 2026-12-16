#pragma once
#include "portable_types.h"
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// Pulse-level XM7 T77 cassette. Callers serialize access and supply elapsed
// time from the same domain as the PTM. No host clock or BASIC-specific HLE.
class CassetteDevice {
public:
    enum class Mode { Play, Record, Stop, Auto };
    struct Position {
        std::size_t index=0;
        std::uint64_t remainingNs=0;
    };
    static constexpr std::uint64_t tickNs=9000;
    static constexpr std::size_t maxImageBytes=64u*1024u*1024u;
    static constexpr std::size_t maxWords=(maxImageBytes-16)/2;
    static std::vector<WORD> decode(const std::vector<BYTE>& bytes);
    static std::vector<BYTE> encode(const std::vector<WORD>& words);
    static CassetteDevice open(const std::string& path,Mode mode);

    bool mounted() const noexcept {return !path_.empty();}
    bool motor() const noexcept {return motor_;}
    bool input() const noexcept;
    bool dirty() const noexcept {return dirty_;}
    Mode mode() const noexcept {return mode_;}
    const std::string& path() const noexcept {return path_;}
    Position position() const noexcept {return position_;}
    std::size_t size() const noexcept {return words_.size();}
    bool eof() const noexcept {return position_.index>=words_.size();}
    // Pulse counter while recording is provisional until motor-off splice.
    std::size_t counter() const noexcept {
        return recording_?motorStart_.index+recorded_.size():position_.index;
    }
    bool recording() const noexcept {return mode_==Mode::Record || recording_;}
    bool writable() const noexcept {return writable_;}
    bool canPrevious() const noexcept;
    bool canNext() const noexcept;
    void seekRecord(bool next);
    void setMode(Mode mode);
    void seek(Position position);
    void rewind() {seek({});}
    // FD00 bit 0 signal, bit 1 motor. Other bits do not affect the tape.
    void writeControl(BYTE value);
    void stopMotor() {writeControl(0);}
    void advanceElapsed(std::uint64_t units,std::uint64_t hz) noexcept;
    // Called only with motor stopped, from the main bus owner, outside the
    // PTM synchronization lock. On failure dirty data remain retryable.
    void flush();
private:
    bool moving() const noexcept {
        return mounted() && motor_ && mode_!=Mode::Stop;
    }
    void normalizePosition() noexcept;
    void advanceNs(std::uint64_t ns) noexcept;
    void appendInterval();
    void finishAutomaticRecording();
    void rebuildRecordStarts();
    std::uint64_t ticksBefore(Position pos) const noexcept;
    std::vector<std::size_t> recordStarts_;
    std::vector<WORD> recorded_;
    Position motorStart_;
    bool recording_=false,writable_=false;
    std::uint64_t wavReplaceStart_=0,wavReplaceEnd_=0;
    bool wavReplace_=false;
    std::vector<WORD> wavReplacement_;
    std::string path_;
    std::vector<WORD> words_;
    Mode mode_=Mode::Stop;
    Position position_;
    bool wav_=false;
    std::vector<BYTE> wavBase_;
    std::size_t wavSavedWords_=0;
    bool motor_=false,output_=false,dirty_=false,markPending_=false;
    std::uint64_t elapsedNs_=0,quantizationNs_=0,phase_=0,phaseHz_=0;
};
