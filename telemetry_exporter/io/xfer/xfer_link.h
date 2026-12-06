/**
 * @file xfer_link.h
 * @brief The serial port as FirmwareSender sees it (#125).
 *
 * ExporterSession adapts its Serial (Windows); tests/exporter/test_firmware_sender.cpp
 * puts an in-memory dash behind it, running the firmware's own consumer and
 * libs/fw_update. Time comes in through XferClock, so no test sleeps.
 */

#ifndef XFER_LINK_H
#define XFER_LINK_H

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>

class XferLink {
 public:
    virtual ~XferLink() = default;

    /** @brief Write all @p len bytes. false when the port is gone; it stays gone (IsOpen()). */
    virtual bool Write(const uint8_t* data, size_t len) = 0;

    /** @brief Copy up to @p capacity bytes that have already arrived; 0 when none have. Never waits. */
    virtual size_t Read(uint8_t* buffer, size_t capacity) = 0;

    /**
     * @brief Use @p baud from now on. On an open port it applies at once; false when the
     *        port refused it, which closes it. On a closed one it is kept for the next open.
     */
    virtual bool SetBaud(uint32_t baud) = 0;

    virtual uint32_t Baud() const = 0;

    /** @brief false once a write, a read or a baud switch failed: the cable is out. */
    virtual bool IsOpen() const = 0;
};

/** Milliseconds on a monotonic clock. */
using XferClock = std::function<std::chrono::milliseconds()>;

#endif /* XFER_LINK_H */
