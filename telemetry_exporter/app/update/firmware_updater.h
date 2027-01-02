/**
 * @file firmware_updater.h
 * @brief Checks the published firmware and downloads it, on a thread of its own (#128).
 *
 * One job at a time: the check, once, then downloads on request. The check reads the
 * release list (firmware_releases.h) and then the newest firmware release's manifest.
 * Nothing is written to disk; a download that fails a check is dropped, so
 * TakeVerified() only ever gives the manifest's firmware, signed with the release key.
 * StartCheck() and StartDownload() belong to one thread (the GUI's); Snapshot() and TakeVerified() may be called from any. The log sink is called
 * from the worker. Platform-free; tested in tests/exporter/test_firmware_download.cpp.
 */

#ifndef FIRMWARE_UPDATER_H
#define FIRMWARE_UPDATER_H

#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "common/log_sink.h"
#include "firmware_policy.h"
#include "http_client.h"

struct VerifiedFirmware {
    std::string version;
    std::vector<uint8_t> image;
};

struct FirmwareUpdaterSnapshot {
    enum class State { kIdle, kChecking, kDownloading };
    State state = State::kIdle;
    bool checked = false;                      // the check has ended, with or without a manifest
    std::optional<FirmwareManifest> manifest;  // when the check found a usable one
    std::string error;                         // the last download's failure; cleared by StartDownload()
};

class FirmwareUpdater {
 public:
    /** @param release_key_pem The key a download must be signed with: kReleaseKeyPem, but for the tests. */
    FirmwareUpdater(std::unique_ptr<HttpClient> http, std::string base_url, std::string release_key_pem, LogSink log);
    ~FirmwareUpdater() = default;  // m_worker requests stop and joins
    FirmwareUpdater(const FirmwareUpdater&) = delete;
    FirmwareUpdater& operator=(const FirmwareUpdater&) = delete;

    /** @brief The first call starts the check; later calls do nothing. */
    void StartCheck();

    /** @brief Download the manifest's firmware. False while busy or without a manifest. */
    bool StartDownload();

    /** @brief Ask a running download to stop; it ends as a failed one. The owning thread's. */
    void CancelDownload();

    FirmwareUpdaterSnapshot Snapshot() const;

    /** @brief The downloaded and checked image, once per verified download. */
    std::optional<VerifiedFirmware> TakeVerified();

 private:
    void Check(std::stop_token stop);
    /* A GET, or "stopped" without one when the owner is closing. */
    HttpResponse Get(const std::string& url, size_t max_bytes, std::stop_token stop);
    /* Each logs its one line when it finds nothing; FetchManifest() logs the good end too. */
    std::optional<std::string> FindNewestRelease(std::stop_token stop);
    std::optional<FirmwareManifest> FetchManifest(const std::string& version, std::stop_token stop);
    void Download(std::stop_token stop, const FirmwareManifest& manifest);

    const std::unique_ptr<HttpClient> m_http;  // used by the worker, unlocked
    const std::string m_base_url;
    const std::string m_release_key_pem;
    const LogSink m_log;
    bool m_check_started = false;  // the owning thread's

    mutable std::mutex m_mutex;  // guards the snapshot and m_verified
    FirmwareUpdaterSnapshot m_snapshot;
    std::optional<VerifiedFirmware> m_verified;

    std::jthread m_worker;  // last member, so it stops before the rest goes away
};

#endif /* FIRMWARE_UPDATER_H */
