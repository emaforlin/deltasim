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

  // Opens the same port with the same settings again, closing it first if it
  // is still open. Keeps the object, so pointers to it stay valid.
  bool reopen();

private:
  bool open();
  void close();

  std::string m_port;
  uint32_t m_baud_rate;
  HANDLE m_hSerial;
  bool m_isOpen;
};
