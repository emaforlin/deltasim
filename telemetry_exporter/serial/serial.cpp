#include "serial.h"
#include <cstddef>
#include <cstdint>

namespace {
/* Upper bound on one write. Only there so a port that stops draining can't
 * freeze the exporter's tick: a normal frame (≤ 69 bytes) leaves in about 6 ms
 * even with the line saturated, and an unplugged USB serial device fails
 * straight away rather than timing out. */
constexpr DWORD kWriteTimeoutMs = 500;
} // namespace

Serial::Serial(const char *port, uint32_t baud_rate)
    : m_port(port), m_baud_rate(baud_rate), m_hSerial(INVALID_HANDLE_VALUE),
      m_isOpen(false) {
  open();
}

Serial::~Serial() { close(); }

bool Serial::open() {
  m_hSerial = CreateFile(m_port.c_str(), GENERIC_READ | GENERIC_WRITE, 0, NULL,
                         OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);

  if (m_hSerial == INVALID_HANDLE_VALUE) {
    return false;
  }

  DCB dcbSerialParams = {};
  dcbSerialParams.DCBlength = sizeof(dcbSerialParams);
  if (!GetCommState(m_hSerial, &dcbSerialParams)) {
    close();
    return false;
  }

  dcbSerialParams.BaudRate = m_baud_rate;
  dcbSerialParams.ByteSize = 8;
  dcbSerialParams.StopBits = ONESTOPBIT;
  dcbSerialParams.Parity = NOPARITY;

  if (!SetCommState(m_hSerial, &dcbSerialParams)) {
    close();
    return false;
  }

  COMMTIMEOUTS timeouts = {};
  timeouts.WriteTotalTimeoutConstant = kWriteTimeoutMs;
  if (!SetCommTimeouts(m_hSerial, &timeouts)) {
    close();
    return false;
  }

  m_isOpen = true;
  return true;
}

void Serial::close() {
  if (m_hSerial != INVALID_HANDLE_VALUE) {
    CloseHandle(m_hSerial);
    m_hSerial = INVALID_HANDLE_VALUE;
  }
  m_isOpen = false;
}

bool Serial::isOpen() const { return m_isOpen; }

bool Serial::write(const uint8_t *data, size_t length) {
  if (!m_isOpen) {
    return false;
  }

  DWORD bytes_written = 0;
  if (!WriteFile(m_hSerial, data, static_cast<DWORD>(length), &bytes_written,
                 NULL) ||
      bytes_written != length) {
    close();
    return false;
  }
  return true;
}

bool Serial::reopen() {
  close();
  return open();
}
