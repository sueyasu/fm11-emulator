#include "WorkerGroup.h"
#include <atomic>
#include <chrono>
#include <stdexcept>
#include <thread>
#include <cstring>

// Avoid assuming that every host schedules all worker threads within a
// fixed sleep interval (especially under CI load).
template<class Predicate>
bool waitUntil(Predicate done,std::chrono::milliseconds timeout=std::chrono::seconds(2)) {
    const auto deadline=std::chrono::steady_clock::now()+timeout;
    while(!done()) {
        if(std::chrono::steady_clock::now()>=deadline)return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

int main() {
    using namespace std::chrono_literals;
#ifdef __linux__
    {
        WorkerGroup workers;
        std::atomic<int> named{0};
        workers.start("fm11-testcpu",[&] {
            char name[16]{};
            named=(::prctl(PR_GET_NAME,name,0UL,0UL,0UL)==0 &&
                   std::strcmp(name,"fm11-testcpu")==0)?1:-1;
            workers.waitFor(1s,workers.wakeGeneration());
        });
        if(!waitUntil([&]{return named.load()!=0;}) || named.load()!=1)return 17;
        workers.stop();
        workers.resetForRestart();
        named=0;
        workers.start("fm11-testsub",[&] {
            char name[16]{};
            named=(::prctl(PR_GET_NAME,name,0UL,0UL,0UL)==0 &&
                   std::strcmp(name,"fm11-testsub")==0)?1:-1;
            workers.waitFor(1s,workers.wakeGeneration());
        });
        if(!waitUntil([&]{return named.load()!=0;}) || named.load()!=1)return 18;
        workers.stop();
    }
#endif
    {
        WorkerGroup workers;
        std::atomic<unsigned> mainSteps{0}, displaySteps{0}, ptmSteps{0};
        workers.start([&]{++mainSteps;});
        workers.start([&]{++displaySteps;});
        workers.start([&]{++ptmSteps;});
        if(!waitUntil([&]{return mainSteps.load()>0 && displaySteps.load()>0 && ptmSteps.load()>0;}))return 1;
        workers.pause();
        const unsigned a=mainSteps,b=displaySteps,c=ptmSteps;
        if(a==0 || b==0 || c==0)return 1;
        std::this_thread::sleep_for(10ms);
        if(mainSteps!=a || displaySteps!=b || ptmSteps!=c)return 2;
        workers.resume();
        if(!waitUntil([&]{return mainSteps.load()>a && displaySteps.load()>b && ptmSteps.load()>c;}))return 3;
        workers.pause();
        workers.stop();
        workers.stop(); // idempotent
    }
    {
        WorkerGroup workers;
        std::atomic<bool> entered{false};
        workers.start([&] {entered=true; throw std::runtime_error("guest worker failure");});
        if(!waitUntil([&]{return entered.load();}))return 4;
        workers.stop();
        try {workers.rethrowWorkerFailure();return 4;}
        catch(const std::runtime_error&) {}
    }
    {
        WorkerGroup workers;
        bool rejected=false;
        try {workers.start({});}
        catch(const std::invalid_argument&) {rejected=true;}
        if(!rejected)return 5;
    }
    {
        WorkerGroup workers;
        std::atomic<unsigned> waits{0};
        workers.start([&] {
            const auto gen=workers.wakeGeneration();
            ++waits;
            workers.waitFor(2s,gen);
        });
        if(!waitUntil([&]{return waits.load()>=1;}))return 6;
        workers.notify();
        if(!waitUntil([&]{return waits.load()>=2;}))return 6;
        // pause and stop must interrupt an otherwise long timed wait.
        workers.pause();
        const auto before=waits.load();
        std::this_thread::sleep_for(5ms);
        if(waits.load()!=before)return 7;
        workers.resume();
        workers.stop();
    }
    // A failed worker must not make pause return while another step
    // still owns guest objects.
    {
        WorkerGroup workers;
        std::atomic<bool> entered{false},release{false},pausedDone{false};
        workers.start([&] {
            entered=true;
            while(!release.load())std::this_thread::yield();
        });
        if(!waitUntil([&]{return entered.load();})) {release=true;return 22;}
        workers.start([] {throw std::runtime_error("injected worker failure");});
        if(!waitUntil([&]{return bool(workers.workerFailure());})) {
            release=true;return 23;
        }
        std::thread control([&]{workers.pause();pausedDone=true;});
        std::this_thread::sleep_for(10ms);
        const bool early=pausedDone.load();
        release=true;
        control.join();
        workers.stop();
        if(early || !pausedDone.load())return 24;
        workers.resetForRestart();
        if(workers.workerFailure())return 25;
    }
    // Stage 4-C GUI reconfiguration: a stopped CPU worker can start a
    // completely fresh execution callback after explicit rearming.
    {
        WorkerGroup workers;
        std::atomic<unsigned> oldSteps{0},newSteps{0};
        workers.start([&]{++oldSteps;});
        if(!waitUntil([&]{return oldSteps.load()>0;}))return 8;
        workers.pause();
        workers.stop();
        try {workers.start([&]{++newSteps;});return 9;}
        catch(const std::logic_error&) {}
        workers.resetForRestart();
        workers.pause(); // establish the gate before creating the thread
        workers.start([&]{++newSteps;});
        workers.pause(); // wait for the newly created thread to park
        std::this_thread::sleep_for(10ms);
        if(newSteps.load()!=0)return 19;
        workers.resume();
        if(!waitUntil([&]{return newSteps.load()>0;}))return 10;
        if(oldSteps.load()==0)return 11;
        workers.pause();
        const auto held=newSteps.load();
        std::this_thread::sleep_for(10ms);
        if(newSteps.load()!=held)return 12;
        workers.stop();
    }
    {
        WorkerGroup workers;
        std::atomic<unsigned> steps{0};
        workers.start([&] {
            const auto gen=workers.wakeGeneration();
            ++steps;
            workers.waitUntil(std::chrono::steady_clock::time_point::max(),gen);
        });
        if(!waitUntil([&]{return steps.load()==1;}))return 13;
        std::this_thread::sleep_for(10ms);
        if(steps!=1)return 14;
        workers.notify();
        if(!waitUntil([&]{return steps.load()==2;}))return 15;
        workers.pause();
        workers.resume();
        workers.stop();
    }
    {
        WorkerGroup workers;
        std::atomic<unsigned> steps{0};
        workers.start([&] {
            const auto gen=workers.wakeGeneration();
            ++steps;
            workers.waitUntil(std::chrono::steady_clock::now()+2ms,gen);
        });
        if(!waitUntil([&]{return steps.load()>=3;}))return 16;
        workers.stop();
    }
    // Repeated apply/reset transitions: a new worker born parked must
    // execute after the reset-and-run gate opens, even if old was paused.
    {
        WorkerGroup workers;
        for(unsigned i=0;i<32;++i) {
            std::atomic<unsigned> steps{0};
            workers.pause();
            workers.start([&]{++steps;workers.waitFor(1ms,workers.wakeGeneration());});
            workers.pause();
            if(steps.load()!=0)return 20;
            workers.resume();
            if(!waitUntil([&]{return steps.load()>0;}))return 21;
            workers.pause();
            workers.stop();
            workers.resetForRestart();
        }
    }
    return 0;
}
