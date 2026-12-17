#pragma once

#include "MachineConfig.h"
#include <stdexcept>
#include <utility>

// HDDs are configured in ascending order and removed in reverse order.
// Existing sparse configuration files remain readable; an occupied slot
// may still be removed even if a preceding slot is empty.
inline bool hddCanSelect(const MachineConfig& cfg,unsigned drive) noexcept {
    if(drive>=cfg.hddImages.size())return false;
    for(unsigned i=0;i<drive;++i)
        if(cfg.hddImages[i].empty())return false;
    return true;
}
inline bool hddCanRemove(const MachineConfig& cfg,unsigned drive) noexcept {
    if(drive>=cfg.hddImages.size() || cfg.hddImages[drive].empty())return false;
    for(unsigned i=drive+1;i<cfg.hddImages.size();++i)
        if(!cfg.hddImages[i].empty())return false;
    return true;
}

// Stage 4-D: independent, headless-testable state for the Settings/Reset UI.
// Editing, applying, booting and saving are deliberately different actions.
// This model never manipulates a running Machine or writes a config file.
// A GUI Reset is a new boot, not a debugger single-step. A failed reset
// must leave the previous guest's run state unchanged.
constexpr bool guiResetPausedAfter(bool wasPaused,bool succeeded) noexcept {
    return succeeded ? false : wasPaused;
}

class PendingMachineSettings {
public:
    explicit PendingMachineSettings(MachineConfig initial)
        : applied_(std::move(initial)) {}

    // Validate first, then atomically stage for the NEXT Reset.
    // Failure must preserve the prior applied configuration.
    void apply(const MachineConfig& edited) {
        (void)serializeMachineConfig(edited);
        MachineConfig next=edited;
        applied_=std::move(next);
        pendingReset_=true;
    }

    const MachineConfig& applied() const noexcept {return applied_;}
    bool hasPendingReset() const noexcept {return pendingReset_;}

    // Cancel/close discards only the uncommitted form contents.
    void discardEdits(MachineConfig& edited) const {edited=applied_;}

    // Only call after successful construction/reset of the new Machine.
    // A failed reset must retain the staged configuration for retry.
    void resetSucceeded(bool usedAppliedSettings) noexcept {
        if(usedAppliedSettings)pendingReset_=false;
    }

    void setDisplayScale(double scale,MachineConfig& edited) {
        applied_.displayScale=edited.displayScale=scale;
    }

    // Main-menu HDD selection stages only the medium for the next reset.
    // Do not apply unrelated, possibly unfinished editor changes.
    void stageHdd(const std::string& path,MachineConfig& edited,unsigned drive=0) {
        MachineConfig next=applied_;
        auto& slot=next.hddImages.at(drive);
        if(!path.empty() && !hddCanSelect(next,drive))
            throw std::invalid_argument("Connect preceding HDDs first");
        if(path.empty() && !slot.empty() && !hddCanRemove(next,drive))
            throw std::invalid_argument("Remove higher-numbered HDDs first");
        slot=path;
        apply(next);
        edited.hddImages.at(drive)=path;
    }

    void stageBubble(const std::string& path,MachineConfig& edited,unsigned slot) {
        MachineConfig next=applied_;
        next.bubbleImages.at(slot)=path;
        apply(next);
        edited.bubbleImages.at(slot)=path;
    }

    // A live FDD exchange is NOT a Reset or Apply. It is immediately
    // reflected in both the editor and the staged machine configuration;
    // other pending hardware edits are unaffected.
    void setMountedFdd(unsigned channel,unsigned drive,
                       const std::string& path,MachineConfig& edited) {
        if(channel>1 || drive>3)
            throw std::out_of_range("FDD channel or drive outside 0..3");
        auto& staged=channel?applied_.floppy2hd:applied_.floppy2d;
        auto& form=channel?edited.floppy2hd:edited.floppy2d;
        staged[drive]=path;
        form[drive]=path;
    }

    void setPrinterOutput(const std::string& path,MachineConfig& edited) {
        applied_.printerOutput=edited.printerOutput=path;
    }

    void setMountedCassette(const std::string& path,bool record,MachineConfig& edited) {
        if(path.empty() && record)
            throw std::invalid_argument("record mode requires a cassette image");
        applied_.cmtImage=edited.cmtImage=path;
        applied_.cmtRecord=edited.cmtRecord=record;
        applied_.cmtReadOnly=edited.cmtReadOnly=false;
    }

private:
    MachineConfig applied_;
    bool pendingReset_=false;
};
