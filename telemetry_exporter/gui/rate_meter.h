/**
 * @file rate_meter.h
 * @brief Frames per second for the GUI's status bar (#56), from the running
 *        frame count in SessionStatus.
 *
 * Platform-free and header-only; tested in tests/exporter/test_rate_meter.cpp.
 */

#ifndef RATE_METER_H
#define RATE_METER_H

#include <cstdint>
#include <deque>

class RateMeter {
 public:
    /* The rate is averaged over about this long, so a frame polled faster than
     * the sim produced it doesn't make the number jump. */
    static constexpr double kWindowSeconds = 1.0;

    /**
     * @param seconds  a monotonic clock reading.
     * @param count    the cumulative count at that moment. A drop means the
     *                 counter restarted (a new session), and starts over.
     */
    void Sample(double seconds, uint64_t count) {
        if (!m_samples.empty() && count < m_samples.back().count) {
            m_samples.clear();
        }
        m_samples.push_back({seconds, count});
        // Keep one sample at or beyond the window's start, so the span covers it.
        while (m_samples.size() > 2 && m_samples[1].seconds <= seconds - kWindowSeconds) {
            m_samples.pop_front();
        }
    }

    /** @brief Counts per second over the window; 0 until two samples apart in time. */
    double Rate() const {
        if (m_samples.size() < 2) return 0.0;
        const Point& first = m_samples.front();
        const Point& last = m_samples.back();
        const double span = last.seconds - first.seconds;
        return span > 0.0 ? static_cast<double>(last.count - first.count) / span : 0.0;
    }

    void Reset() { m_samples.clear(); }

 private:
    struct Point {
        double seconds;
        uint64_t count;
    };
    std::deque<Point> m_samples;
};

#endif /* RATE_METER_H */
