#pragma once
#include "ThreadName.h"
#include <atomic>
#include <cerrno>
#include <chrono>
#include <functional>
#include <mutex>
#include <poll.h>
#include <fcntl.h>
#include <stdexcept>
#include <thread>
#include <unistd.h>
#include <utility>

// One-shot host readiness notification. Only the CPU owner reads/writes
// the endpoint. The waiter never takes a guest/bus/USART lock.
class SerialReadiness {
public:
    SerialReadiness(int fd,std::function<void()> wake):fd_(fd),wake_(std::move(wake)) {
        if(pipe(control_)!=0)throw std::runtime_error("serial readiness pipe failed");
        for(int p:control_) {
            if(fcntl(p,F_SETFL,O_NONBLOCK)<0 || fcntl(p,F_SETFD,FD_CLOEXEC)<0) {
                close(control_[0]);close(control_[1]);
                throw std::runtime_error("serial readiness pipe setup failed");
            }
        }
        try {thread_=std::thread([this]{run();});}
        catch(...) {close(control_[0]);close(control_[1]);throw;}
    }
    ~SerialReadiness() {
        stopping_=true;
        signal();
        if(thread_.joinable())thread_.join();
        close(control_[0]);close(control_[1]);
    }
    SerialReadiness(const SerialReadiness&)=delete;
    SerialReadiness& operator=(const SerialReadiness&)=delete;

    // Rearm after a completed I/O pass. Do not interrupt poll for an
    // unchanged arm; the CPU may service many batches per millisecond.
    void arm(bool write) {
        const short events=static_cast<short>(POLLIN|(write?POLLOUT:0));
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if(events_==events && armed_)return;
            events_=events;armed_=true;++generation_;
        }
        signal();
    }
    bool ready() const {return ready_.load(std::memory_order_acquire);}
    void consume() {ready_.store(false,std::memory_order_release);}
private:
    void signal() noexcept {
        const char c=0;
        ssize_t n;
        do {n=::write(control_[1],&c,1);}while(n<0 && errno==EINTR);
    }
    void run() {
        (void)setCurrentThreadName("fm11-serial");
        while(!stopping_) {
            short events=0;
            unsigned long generation=0;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                if(armed_)events=events_;
                generation=generation_;
            }
            pollfd fds[2]={{control_[0],POLLIN,0},
                          {events?fd_:-1,events,0}};
            const int n=poll(fds,2,-1);
            if(n<0) {
                if(errno==EINTR)continue;
                ready_=true;wake_();return;
            }
            if(fds[0].revents) {
                char buf[64];
                while(::read(control_[0],buf,sizeof(buf))>0) {}
            }
            if(stopping_)break;
            if(fds[1].revents) {
                bool notify=false;
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    if(armed_ && generation==generation_) {
                        armed_=false;
                        ready_.store(true,std::memory_order_release);
                        notify=true;
                    }
                }
                if(notify)wake_();
            }
        }
    }
    int fd_;
    int control_[2]{-1,-1};
    std::function<void()> wake_;
    std::thread thread_;
    std::mutex mutex_;
    std::atomic<bool> stopping_{false},ready_{true};
    short events_=0;
    bool armed_=false;
    unsigned long generation_=0;
};
