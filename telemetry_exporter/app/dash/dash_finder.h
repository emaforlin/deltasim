/**
 * @file dash_finder.h
 * @brief Port "auto" (#229): which serial port is the dash on?
 *
 * Rounds over the COM ports present, one port at a time: open it, send GET_INFO
 * and wait up to kDashProbeWindow for a DEVICE_INFO. The first port that answers
 * is the dash and stays open; every other one is closed. Nothing but GET_INFO is
 * written to a port. A round without an answer is followed by the next one
 * kDashProbeEvery later, with a fresh port list.
 *
 * Ports and time are injected. Platform-free; tested in
 * tests/exporter/test_dash_finder.cpp.
 */

#ifndef DASH_FINDER_H
#define DASH_FINDER_H

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "app/platform/devices.h"  // ComPortInfo; no <windows.h>
#include "common/log_sink.h"
#include "dash_info.h"
#include "dash_stream_reader.h"

/* How long a port has to answer. A dash answers within a frame or two; the
 * margin is for one that is busy loading a skin. */
constexpr std::chrono::milliseconds kDashProbeWindow{1000};
/* From the end of a round without an answer to the next one. */
constexpr std::chrono::milliseconds kDashProbeEvery{1000};

/** The COM ports as DashFinder uses them: at most one open at a time. */
class DashProbePorts {
 public:
    virtual ~DashProbePorts() = default;
    virtual std::vector<ComPortInfo> List() = 0;
    virtual bool Open(const std::string& port) = 0;  // a ComPortInfo::port
    virtual bool Write(const uint8_t* data, size_t len) = 0;
    virtual size_t Read(uint8_t* buffer, size_t capacity) = 0;  // never waits; 0: nothing there
    virtual bool IsOpen() const = 0;
    virtual void Close() = 0;  // fine when none is open
};

/** @brief The port the dash answered on, and what it said. */
struct FoundDash {
    std::string port;  // a ComPortInfo::port
    DashDeviceInfo info;
};

class DashFinder {
 public:
    using Ms = std::chrono::milliseconds;

    /** `next_seq` gives each probe its own: the dash drops a repeated (command, seq). */
    DashFinder(DashProbePorts& ports, std::function<uint8_t()> next_seq, LogSink log);

    /** @brief Start searching, at the start and each time the dash is lost. */
    void Start(Ms now);
    bool Searching() const { return m_searching; }

    /** @brief One step, once per session tick. Returns the dash, once; its port is left open. */
    std::optional<FoundDash> Tick(Ms now);

 private:
    void StartRound();
    void OpenNext(Ms now);
    std::optional<DashDeviceInfo> ReadAnswer();
    void EndRound(Ms now);

    DashProbePorts& m_ports;
    std::function<uint8_t()> m_next_seq;
    LogSink m_log;

    bool m_searching = false;
    bool m_in_round = false;
    Ms m_next_round{0};
    std::deque<std::string> m_queue;  // ports left in this round
    std::string m_current;            // the one being asked; empty: none
    Ms m_deadline{0};
    DashStreamReader m_reader;
    std::vector<std::string> m_silent, m_unopened;  // this round's, for the log
    std::string m_reported;                         // what the last "No dash found" said
    std::string m_last_port;                        // where the dash was last found: asked first
};

#endif /* DASH_FINDER_H */
