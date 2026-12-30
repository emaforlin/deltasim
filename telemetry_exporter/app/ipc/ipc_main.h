/**
 * @file ipc_main.h
 * @brief `telemetry_exporter --ipc` (#230): stdin, stdout, the session and the devices.
 *
 * Windows only, and part of the executable rather than of the ipc library. What a
 * command does is ipc_server.h.
 */

#ifndef IPC_MAIN_H
#define IPC_MAIN_H

#include <string>
#include <vector>

/**
 * @brief Run until stdin closes or `quit`, then end the process.
 * @param args what follows --ipc.
 * @return 1 if it could not take stdout; otherwise it does not return.
 */
int RunIpc(const std::vector<std::string>& args);

#endif /* IPC_MAIN_H */
