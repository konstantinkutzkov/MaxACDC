#pragma once

#include <chrono>
#include <cstdint>

namespace accusolver {

// Estimates the total time of a frequent, often very short operation. It reads
// the clock on every 64th call only and scales the sampled time by the number
// of calls, so the timing costs about a nanosecond per call instead of tens.
class SampledTimer {
public:
    // Times the enclosing scope if this call is sampled.
    class Scope {
    public:
        explicit Scope(SampledTimer& timer) : timer_(timer), sampled_((++timer.calls_ & 63) == 0) {
            if (sampled_) start_ = Clock::now();
        }
        ~Scope() {
            if (sampled_) {
                timer_.sampled_time_ += Clock::now() - start_;
                ++timer_.sampled_calls_;
            }
        }
        Scope(const Scope&) = delete;
        Scope& operator=(const Scope&) = delete;

    private:
        SampledTimer& timer_;
        bool sampled_;
        std::chrono::steady_clock::time_point start_;
    };

    // The estimated total time in seconds.
    double seconds() const {
        if (sampled_calls_ == 0) return 0.0;
        return std::chrono::duration<double>(sampled_time_).count() * static_cast<double>(calls_) /
               static_cast<double>(sampled_calls_);
    }
    std::uint64_t calls() const { return calls_; }

private:
    using Clock = std::chrono::steady_clock;
    std::uint64_t calls_ = 0;
    std::uint64_t sampled_calls_ = 0;
    Clock::duration sampled_time_{0};
};

}  // namespace accusolver
