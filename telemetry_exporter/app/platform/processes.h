/**
 * @file processes.h
 * @brief The programs running now: what tells Assetto Corsa from ACC, which
 *        publish their shared memory under the same names (see
 *        providers/common/kunos_game.h).
 *
 * No <windows.h> in this header; processes.cpp has it. Strings are UTF-8.
 */

#ifndef PROCESSES_H
#define PROCESSES_H

#include <string>
#include <vector>

/** @brief The executable file name of every running process ("acs.exe"); empty if the snapshot fails. */
std::vector<std::string> ListProcessNames();

#endif /* PROCESSES_H */
