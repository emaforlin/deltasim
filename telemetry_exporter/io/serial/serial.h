#pragma once

#include <cstdint>
#include <stdio.h>
#include <string>
#include <windows.h>

class Serial {
public:
  Serial(const char *port, uint32_t baud_rate);
  ~Serial();
  Serial(const Serial &) = delete;
  Serial &operator=(const Serial &) = delete;

  bool isOpen() const;

  // A failed or short write closes the port: isOpen() turns false and the
  // owner decides when to reopen() it (the dash was unplugged or rebooted).
  bool write(const uint8_t *data, size_t length);

  // Copies up to `capacity` bytes the driver has already received and returns
  // at once with their count, 0 when nothing is waiting (#122: the dash's log
  // lines and DEVICE_INFO frames). A failed read closes the port, like write().
  size_t read(uint8_t *buffer, size_t capacity);

  // Opens the same port with the same settings again, closing it first if it
  // is still open. Keeps the object, so pointers to it stay valid.
  bool reopen();

  // Uses `baud_rate` from now on (#125: update-fw's switch to 921600 and back).
  // An open port switches at once through SetCommState(), RTS and DTR still
  // low; one that refuses is closed, like a failed write, and reopen() then
  // starts clean. A closed port keeps the rate for its next open.
  bool setBaud(uint32_t baud_rate);
  uint32_t baud() const { return m_baud_rate; }

private:
  bool open();
  void close();

  std::string m_port;
  uint32_t m_baud_rate;
  HANDLE m_hSerial;
  bool m_isOpen;
};
