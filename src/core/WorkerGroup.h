#pragma once
#include "ThreadName.h"

#include <condition_variable>
#include <chrono>
#include <cstdint>
#include <cstddef>
#include <exception>
#include <functional>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

// Lifecycle control for the future main CPU, display CPU and PTM workers.
// This class does NOT make device memory thread-safe. CPU/device ownership
// and shared bus arbitration must be established before starting those workers.
// Each step must be finite and must return at an instruction/event boundary.
class WorkerGroup {
public:
    using Step=std::function<void()>;
    WorkerGroup()=default;
    WorkerGroup(const WorkerGroup&)=delete;
    WorkerGroup& operator=(const WorkerGroup&)=delete;
    ~WorkerGroup() { stop(); }

    void start(Step step) {start("",std::move(step));}
    void start(std::string name,Step step) {
        if(!step)throw std::invalid_argument("worker step must not be empty");
        std::lock_guard<std::mutex> lock(mutex_);
        if(stopping_)throw std::logic_error("worker group has been stopped");
        // All workers start in the same paused/running state, with no
        // implicit device ownership or background activity in legacy mode.
        workers_.emplace_back([this,name=std::move(name),step=std::move(step)] {
            if(!name.empty())(void)setCurrentThreadName(name.c_str());
            try {
                for(;;) {
                    {
                        std::unique_lock<std::mutex> lock(mutex_);
                        if(paused_) {
                            ++parked_;
                            changed_.notify_all();
                            changed_.wait(lock,[this]{return stopping_ || !paused_;});
                            --parked_;
                            changed_.notify_all();
                        }
                        if(stopping_)return;
                        ++active_;
                    }
                    // No lock is held during guest execution.
                    try {step();}
                    catch(...) {
                        std::lock_guard<std::mutex> lock(mutex_);
                        if(!failure_)failure_=std::current_exception();
                        stopping_=true;
                        --active_;
                        changed_.notify_all();
                        return;
                    }
                    {
                        std::lock_guard<std::mutex> lock(mutex_);
                        --active_;
                        changed_.notify_all();
                    }
                }
            } catch(...) {
                std::lock_guard<std::mutex> lock(mutex_);
                if(!failure_)failure_=std::current_exception();
                stopping_=true;
                changed_.notify_all();
            }
        });
    }

    std::uint64_t wakeGeneration() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return wakeGeneration_;
    }
    void notify() {
        std::lock_guard<std::mutex> lock(mutex_);
        ++wakeGeneration_;
        changed_.notify_all();
    }
    // An interruptible wait inside a worker step. stop/pause also wake it.
    void waitFor(std::chrono::nanoseconds duration,std::uint64_t observed) {
        std::unique_lock<std::mutex> lock(mutex_);
        changed_.wait_for(lock,duration,[this,observed] {
            return stopping_ || paused_ || wakeGeneration_!=observed;
        });
    }
    // Absolute monotonic deadline; max means no scheduled event.
    // The generation is sampled before inspecting device state, so a
    // register write racing with the calculation cannot lose a wakeup.
    void waitUntil(std::chrono::steady_clock::time_point deadline,
                   std::uint64_t observed) {
        std::unique_lock<std::mutex> lock(mutex_);
        const auto ready=[this,observed] {
            return stopping_ || paused_ || wakeGeneration_!=observed;
        };
        if(deadline==std::chrono::steady_clock::time_point::max())
            changed_.wait(lock,ready);
        else
            changed_.wait_until(lock,deadline,ready);
    }
    void pause() {
        std::unique_lock<std::mutex> lock(mutex_);
        if(stopping_) {
            changed_.wait(lock,[this]{return active_==0;});
            return;
        }
        paused_=true;
        changed_.notify_all();
        // Wait for every worker to finish the current step. The caller can
        // now take a consistent snapshot or change configuration.
        changed_.wait(lock,[this] {
            return active_==0 && (stopping_ || parked_==workers_.size());
        });
    }
    void resume() {
        std::lock_guard<std::mutex> lock(mutex_);
        paused_=false;
        changed_.notify_all();
    }
    void stop() noexcept {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stopping_=true;
            paused_=false;
            changed_.notify_all();
        }
        // Only the owning/control thread may stop or destroy this group.
        for(auto& worker:workers_)
            if(worker.joinable())worker.join();
        workers_.clear();
    }
    // Reuse the scheduler after a full machine rebuild. stop() remains
    // terminal unless this operation is requested explicitly by the
    // UI/control thread when no worker exists.
    void resetForRestart() {
        std::lock_guard<std::mutex> lock(mutex_);
        if(!stopping_ || !workers_.empty() || active_ || parked_)
            throw std::logic_error("resetForRestart requires stopped workers");
        stopping_=false;
        paused_=false;
        failure_=nullptr;
        wakeGeneration_=0;
    }

    std::exception_ptr workerFailure() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return failure_;
    }
    void rethrowWorkerFailure() const {
        std::lock_guard<std::mutex> lock(mutex_);
        if(failure_)std::rethrow_exception(failure_);
    }
private:
    mutable std::mutex mutex_;
    std::condition_variable changed_;
    std::vector<std::thread> workers_;
    std::size_t active_=0,parked_=0;
    bool paused_=false,stopping_=false;
    std::uint64_t wakeGeneration_=0;
    std::exception_ptr failure_;
};
