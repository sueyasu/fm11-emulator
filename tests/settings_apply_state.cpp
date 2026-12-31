#include "PendingMachineSettings.h"
#include "SerialDipMenu.h"
#include <stdexcept>
#include <string>

// Stage 4-D integration regression for the real SettingsGui state model.
// Requires no display server, keyboard focus or external disk images.
int main() {
    MachineConfig boot;
    boot.ramKiB=256;
    boot.floppy2d[0]="boot-a.d88";
    boot.floppy2hd[2]="hd-old.d88";
    PendingMachineSettings state(boot);
    if(state.hasPendingReset() || state.applied().ramKiB!=256)return 1;

    MachineConfig editor=boot;
    editor.ramKiB=512;
    editor.main6809Cpu=CpuType::HD6309;
    editor.hddImages[0]="disk1.img";
    // Close without Apply must never affect next Reset.
    state.discardEdits(editor);
    if(editor.ramKiB!=256 || editor.main6809Cpu!=CpuType::MC6809 ||
       !editor.hddImages[0].empty() || state.hasPendingReset())return 2;

    editor.ramKiB=512;
    editor.main6809Cpu=CpuType::HD6309;
    editor.hddImages[0]="disk1.img";
    state.apply(editor);
    if(!state.hasPendingReset() || state.applied().ramKiB!=512 ||
       state.applied().main6809Cpu!=CpuType::HD6309 ||
       state.applied().hddImages[0]!="disk1.img")return 3;
    // Applying changes the next boot only; the independently running
    // configuration is still the original instance.
    if(boot.ramKiB!=256 || boot.main6809Cpu!=CpuType::MC6809)return 4;

    // A second editor session can be closed without erasing the first Apply.
    editor.ramKiB=768;
    editor.hddImages[0]="unsaved.img";
    state.discardEdits(editor);
    if(editor.ramKiB!=512 || editor.hddImages[0]!="disk1.img" ||
       !state.hasPendingReset())return 5;

    // Reject invalid Apply without replacing previously staged settings.
    editor.ramKiB=192;
    try {state.apply(editor);return 6;}
    catch(const std::invalid_argument&) {}
    if(state.applied().ramKiB!=512 || !state.hasPendingReset())return 7;
    state.discardEdits(editor);

    // Reset that fails to boot the staged configuration keeps it for retry.
    state.resetSucceeded(false);
    if(!state.hasPendingReset())return 8;
    state.resetSucceeded(true);
    if(state.hasPendingReset() || state.applied().ramKiB!=512)return 9;

    // Live FDD changes must reach the actual next-reset image, including
    // after Apply has already staged unrelated CPU/RAM changes.
    editor.ramKiB=640;
    state.apply(editor);
    state.setMountedFdd(0,0,"live-b.d88",editor);
    state.setMountedFdd(1,2,"hd-new.d88",editor);
    if(editor.floppy2d[0]!="live-b.d88" ||
       state.applied().floppy2d[0]!="live-b.d88" ||
       state.applied().floppy2hd[2]!="hd-new.d88" ||
       state.applied().ramKiB!=640 ||
       !state.hasPendingReset())return 10;
    editor.ramKiB=1024;
    state.discardEdits(editor);
    if(editor.ramKiB!=640 || editor.floppy2d[0]!="live-b.d88")return 11;

    // Eject takes effect immediately but does not erase staged CPU settings.
    state.setMountedFdd(0,0,"",editor);
    if(!editor.floppy2d[0].empty() ||
       !state.applied().floppy2d[0].empty() ||
       state.applied().ramKiB!=640)return 12;

    try {state.setMountedFdd(2,0,"bad",editor);return 13;}
    catch(const std::out_of_range&) {}
    try {state.setMountedFdd(0,4,"bad",editor);return 14;}
    catch(const std::out_of_range&) {}
    if(!state.hasPendingReset())return 15;
    state.resetSucceeded(true);
    if(state.hasPendingReset())return 16;
    // Main-menu HDD choice must survive opening/closing Settings and
    // must request a reset even if Apply has not been clicked.
    editor.ramKiB=1024;
    state.stageHdd("menu.img",editor);
    if(!state.hasPendingReset() || state.applied().hddImages[0]!="menu.img" ||
       editor.hddImages[0]!="menu.img" || state.applied().ramKiB!=640 ||
       editor.ramKiB!=1024)return 17;
    state.discardEdits(editor);
    if(editor.hddImages[0]!="menu.img" || editor.ramKiB!=640)return 18;
    state.resetSucceeded(true);
    if(state.hasPendingReset())return 19;
    state.stageHdd("",editor);
    if(!state.hasPendingReset() || !state.applied().hddImages[0].empty() ||
       !editor.hddImages[0].empty())return 20;
    // Eject is staged, not a live detach; preserve unrelated staged edits.
    editor.ramKiB=768;
    editor.hddImages[0]="next.img";
    state.apply(editor);
    editor.ramKiB=1024;
    state.stageHdd("",editor);
    if(!state.hasPendingReset() || !state.applied().hddImages[0].empty() ||
       !editor.hddImages[0].empty() || state.applied().ramKiB!=768 ||
       editor.ramKiB!=1024)return 21;
    state.discardEdits(editor);
    if(!editor.hddImages[0].empty() || editor.ramKiB!=768)return 22;
    state.resetSucceeded(true);
    if(state.hasPendingReset())return 23;
    state.stageHdd("replacement.hdd",editor);
    if(!state.hasPendingReset() || state.applied().hddImages[0]!="replacement.hdd")return 24;
    state.setDisplayScale(1.5,editor);
    if(state.applied().displayScale!=1.5 || editor.displayScale!=1.5 ||
       state.applied().hddImages[0]!="replacement.hdd" || !state.hasPendingReset())return 27;
    // Indexed menu changes must preserve other staged drives and editor edits.
    editor.hddImages[1]="unapplied.img";
    if(!hddCanSelect(state.applied(),0) || !hddCanSelect(state.applied(),1) ||
       hddCanSelect(state.applied(),2) || hddCanSelect(state.applied(),3))return 31;
    try {state.stageHdd("unit3.img",editor,3);return 32;}
    catch(const std::invalid_argument&) {}
    if(!state.applied().hddImages[3].empty() ||
       editor.hddImages[1]!="unapplied.img")return 33;
    state.stageHdd("unit1.img",editor,1);
    state.stageHdd("unit2.img",editor,2);
    editor.hddImages[1]="unapplied.img";
    state.stageHdd("unit3.img",editor,3);
    if(state.applied().hddImages[3]!="unit3.img" ||
       state.applied().hddImages[0]!="replacement.hdd" ||
       state.applied().hddImages[1]!="unit1.img" ||
       editor.hddImages[1]!="unapplied.img")return 28;
    if(hddCanRemove(state.applied(),0) || hddCanRemove(state.applied(),1) ||
       hddCanRemove(state.applied(),2) || !hddCanRemove(state.applied(),3))return 34;
    try {state.stageHdd("",editor,0);return 35;}
    catch(const std::invalid_argument&) {}
    if(state.applied().hddImages[0]!="replacement.hdd")return 36;
    state.stageHdd("",editor,3);
    state.stageHdd("",editor,2);
    state.stageHdd("",editor,1);
    if(hddCanSelect(state.applied(),2) || !hddCanRemove(state.applied(),0))return 37;
    if(!state.applied().hddImages[3].empty() ||
       state.applied().hddImages[0]!="replacement.hdd")return 29;
    try {state.stageHdd("bad.img",editor,4);return 30;}
    catch(const std::out_of_range&) {}
    // CMT live changes survive pending Apply, cancel and Reset without
    // applying unrelated editor changes.
    editor.ramKiB=384;
    state.apply(editor);
    state.setMountedCassette("tape.t77",true,editor);
    if(!state.hasPendingReset() || !state.applied().cmtRecord ||
       state.applied().cmtImage!="tape.t77" || state.applied().ramKiB!=384)return 38;
    editor.ramKiB=768;
    state.setMountedCassette("tape.t77",false,editor);
    if(editor.ramKiB!=768 || state.applied().cmtRecord || editor.cmtRecord)return 39;
    state.discardEdits(editor);
    if(editor.ramKiB!=384 || editor.cmtImage!="tape.t77")return 40;
    try {state.setMountedCassette("",true,editor);return 41;}
    catch(const std::invalid_argument&) {}
    if(state.applied().cmtImage!="tape.t77")return 42;
    state.setMountedCassette("",false,editor);
    if(!editor.cmtImage.empty() || !state.applied().cmtImage.empty() ||
       !state.hasPendingReset())return 43;
    // Live printer selection updates only the output path, not other
    // unapplied edits or the pending Reset flag.
    editor.ramKiB=768;
    state.setPrinterOutput("live.raw",editor);
    if(state.applied().printerOutput!="live.raw" || editor.printerOutput!="live.raw" ||
       state.applied().ramKiB!=384 || editor.ramKiB!=768 || !state.hasPendingReset())return 44;
    state.discardEdits(editor);
    if(editor.printerOutput!="live.raw" || editor.ramKiB!=384)return 45;
    state.resetSucceeded(true);
    state.setPrinterOutput("",editor);
    if(!state.applied().printerOutput.empty() || !editor.printerOutput.empty() ||
       state.hasPendingReset())return 46;
    // Bubble media are staged, independent of uncommitted editor changes.
    editor.ramKiB=768;
    state.stageBubble("boot.bub",editor,3);
    if(!state.hasPendingReset() || state.applied().bubbleImages[3]!="boot.bub" ||
       editor.bubbleImages[3]!="boot.bub" || state.applied().ramKiB!=384 ||
       editor.ramKiB!=768)return 47;
    state.discardEdits(editor);
    if(editor.bubbleImages[3]!="boot.bub" || editor.ramKiB!=384)return 48;
    state.resetSucceeded(true);
    state.stageBubble("",editor,3);
    if(!state.hasPendingReset() || !editor.bubbleImages[3].empty() ||
       !state.applied().bubbleImages[3].empty())return 49;
    try {state.stageBubble("bad.bub",editor,4);return 50;}
    catch(const std::out_of_range&) {}
    // Enabling optional hardware is a staged configuration change.
    // Disabling must retain media, and unapplied editor changes do not
    // affect the staged enable state or its saved paths.
    editor.bubbleEnabled=editor.cmtEnabled=editor.printerEnabled=editor.lightPenEnabled=true;
    editor.bubbleImages[0]="retained.bub";
    editor.cmtImage="retained.t77";
    editor.printerOutput="retained.raw";
    state.apply(editor);
    if(boot.bubbleEnabled || boot.cmtEnabled || boot.printerEnabled || boot.lightPenEnabled ||
       !state.applied().bubbleEnabled || !state.applied().cmtEnabled ||
       !state.applied().printerEnabled || !state.applied().lightPenEnabled)return 51;
    editor.bubbleEnabled=editor.cmtEnabled=editor.printerEnabled=editor.lightPenEnabled=false;
    state.discardEdits(editor);
    if(!editor.bubbleEnabled || !editor.cmtEnabled || !editor.printerEnabled || !editor.lightPenEnabled)return 52;
    editor.bubbleEnabled=editor.cmtEnabled=editor.printerEnabled=editor.lightPenEnabled=false;
    state.apply(editor);
    if(state.applied().bubbleEnabled || state.applied().cmtEnabled || state.applied().printerEnabled ||
       state.applied().lightPenEnabled || !state.hasPendingReset() ||
       state.applied().bubbleImages[0]!="retained.bub" || state.applied().cmtImage!="retained.t77" ||
       state.applied().printerOutput!="retained.raw")return 53;
    // The serial DIP menu must use raw switch values, not baud rates or
    // the indices in the speed-sorted combo. Preserve all 32 settings.
    const auto& menu=fm11::serialDipBaudMenuOrder();
    constexpr unsigned documented[]={8,9,0,1,2,3,4,5};
    constexpr const char* labels[]={"8 (300bps)","9 (600bps)",
        "0 (1200bps)","1 (2400bps)","2 (4800bps)","3 (9600bps)",
        "4 (19200bps)","5 (38400bps, derived)"};
    std::array<bool,32> seen{};
    for(unsigned i=0;i<menu.size();++i) {
        const auto dip=menu[i];
        if(dip>=seen.size() || seen[dip])return 54;
        seen[dip]=true;
        const auto caption=fm11::serialDipBaudCaption(dip,"derived","unsupported");
        if(i<8) {
            if(dip!=documented[i] || caption!=labels[i])return 55;
        } else {
            if(Fm11SerialClock::asyncClockHz(dip) ||
               caption!=std::to_string(dip)+" (unsupported)")return 56;
            if(i>8 && dip<menu[i-1])return 57;
        }
        editor.dipSerialBaudSwitches=dip;
        state.apply(editor);
        if(state.applied().dipSerialBaudSwitches!=dip)return 58;
        state.discardEdits(editor);
        if(editor.dipSerialBaudSwitches!=dip)return 59;
    }
    // Reset-and-run must not inherit an inspection pause from the old CPU.
    for(bool prior:{false,true}) {
        if(guiResetPausedAfter(prior,true))return 25;
        if(guiResetPausedAfter(prior,false)!=prior)return 26;
    }
    return 0;
}
