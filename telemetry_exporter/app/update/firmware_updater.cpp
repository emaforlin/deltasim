#include "firmware_updater.h"

#include <utility>

#include "firmware_download.h"
#include "firmware_manifest.h"
#include "io/xfer/firmware_image.h"

using State = FirmwareUpdaterSnapshot::State;

FirmwareUpdater::FirmwareUpdater(std::unique_ptr<HttpClient> http, std::string base_url, std::string release_key_pem,
                                 LogSink log)
    : m_http(std::move(http)),
      m_base_url(NormalizeBaseUrl(std::move(base_url))),
      m_release_key_pem(std::move(release_key_pem)),
      m_log(std::move(log)) {}

void FirmwareUpdater::StartCheck() {
    if (m_check_started) {
        return;
    }
    m_check_started = true;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_snapshot.state = State::kChecking;
    }
    m_worker = std::jthread([this](std::stop_token stop) { Check(stop); });
}

bool FirmwareUpdater::StartDownload() {
    FirmwareManifest manifest;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_snapshot.state != State::kIdle || !m_snapshot.manifest) {
            return false;
        }
        manifest = *m_snapshot.manifest;
        m_snapshot.state = State::kDownloading;
        m_snapshot.error.clear();
        m_verified.reset();
    }
    /* Unlocked: this joins the previous worker, which has finished its job. */
    m_worker = std::jthread([this, manifest](std::stop_token stop) { Download(stop, manifest); });
    return true;
}

void FirmwareUpdater::CancelDownload() {
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_snapshot.state != State::kDownloading) {
            return;
        }
    }
    m_worker.request_stop();
}

FirmwareUpdaterSnapshot FirmwareUpdater::Snapshot() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_snapshot;
}

std::optional<VerifiedFirmware> FirmwareUpdater::TakeVerified() {
    std::lock_guard<std::mutex> lock(m_mutex);
    return std::exchange(m_verified, std::nullopt);
}

/* Each job logs before it publishes its end, so whoever sees it idle sees its lines. */

void FirmwareUpdater::Check(std::stop_token stop) {
    const std::string url = ManifestUrl(m_base_url);
    const HttpResponse response = m_http->Get(url, kManifestMaxBytes, stop);

    std::optional<FirmwareManifest> manifest;
    if (!response.ok) {
        m_log(LogLevel::kInfo, "Firmware check: could not reach " + url + ": " + response.error +
                                   "; not checking again until the next start.");
    } else {
        ManifestParse parse = ParseFirmwareManifest(std::string(response.body.begin(), response.body.end()));
        manifest = std::move(parse.manifest);
        if (manifest) {
            m_log(LogLevel::kInfo, "Firmware check: " + manifest->version + " is published (protocol " +
                                       std::to_string(manifest->proto_major) + "." +
                                       std::to_string(manifest->proto_minor) + ", layout " +
                                       std::to_string(manifest->layout) + ").");
        } else {
            m_log(LogLevel::kError, "Firmware check: " + url + ": " + parse.error +
                                        "; not checking again until the next start.");
        }
    }

    std::lock_guard<std::mutex> lock(m_mutex);
    m_snapshot.manifest = std::move(manifest);
    m_snapshot.checked = true;
    m_snapshot.state = State::kIdle;
}

void FirmwareUpdater::Download(std::stop_token stop, const FirmwareManifest& manifest) {
    const std::string url = FirmwareUrl(m_base_url, manifest);
    m_log(LogLevel::kInfo, "Firmware " + manifest.version + ": downloading " + url + ".");
    HttpResponse response = m_http->Get(url, kFirmwareSlotSize, stop);

    const std::string reason =
        response.ok ? CheckDownloadedFirmware(response.body, manifest, m_release_key_pem) : response.error;
    std::string error;
    if (reason.empty()) {
        m_log(LogLevel::kInfo, "Firmware " + manifest.version + ": downloaded and checked, " +
                                   std::to_string(response.body.size()) + " bytes.");
    } else {
        error = "Firmware " + manifest.version + ": " + reason + "; nothing was sent to the dash.";
        m_log(LogLevel::kError, error);
    }

    std::lock_guard<std::mutex> lock(m_mutex);
    if (error.empty()) {
        m_verified = VerifiedFirmware{manifest.version, std::move(response.body)};
    }
    m_snapshot.error = std::move(error);
    m_snapshot.state = State::kIdle;
}
