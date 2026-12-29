/**
 * @file ipc_backend.h
 * @brief What the --ipc server needs from Windows: the session and the devices (#230).
 *
 * ipc_main.cpp implements it over SessionRunner and app/platform/; the tests fake it.
 */

#ifndef IPC_BACKEND_H
#define IPC_BACKEND_H

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "app/console/console_commands.h"
#include "app/platform/devices.h"  // ComPortInfo, JoystickInfo, CapturedButton; no <windows.h>
#include "app/session/session_status.h"
#include "common/exporter_config.h"
#include "ipc_protocol.h"  // CaptureTarget

class IpcBackend {
 public:
    virtual ~IpcBackend() = default;

    /* As SessionRunner: Start() restarts, and what is queued while stopped is dropped. */
    virtual bool Start(const ExporterConfig& config) = 0;
    virtual void Stop() = 0;
    virtual SessionStatus Status() const = 0;
    virtual void Send(PendingCommand command) = 0;
    /* A command is still waiting for the session: stopping now would lose it. */
    virtual bool CommandsQueued() const = 0;
    virtual void SetBindings(const ScreenBindings& bindings) = 0;
    virtual void UpdateFirmware(std::vector<uint8_t> image, std::string label) = 0;
    virtual void CancelFirmwareUpdate() = 0;

    virtual std::vector<ComPortInfo> SerialPorts() = 0;
    virtual std::vector<JoystickInfo> Joysticks() = 0;
    virtual void StartCapture(CaptureTarget target) = 0;  // ends any other
    virtual void CancelCapture() = 0;
    virtual std::optional<int> PollKey() = 0;  // KeyCapture::Poll()
    virtual std::optional<CapturedButton> PollButton() = 0;
};

#endif /* IPC_BACKEND_H */
