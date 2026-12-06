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

  /* The dash's UART port goes through a USB-UART with the ESP32 auto-reset
   * circuit: RTS drives EN, DTR drives GPIO0 (esptool, "Boot Mode Selection").
   * GetCommState() returns whatever the driver asserts on open, and RTS asserted
   * alone holds the chip in reset: a black dash for as long as the port is open.
   * Both lines go low, RTS first: from both asserted, dropping DTR first would
   * pass through RTS alone (a reset), while DTR alone only pulls GPIO0, which the
   * chip samples at reset only. SetCommState() below keeps them low. */
  EscapeCommFunction(m_hSerial, CLRRTS);
  EscapeCommFunction(m_hSerial, CLRDTR);
  dcbSerialParams.fRtsControl = RTS_CONTROL_DISABLE;
  dcbSerialParams.fDtrControl = DTR_CONTROL_DISABLE;

  if (!SetCommState(m_hSerial, &dcbSerialParams)) {
    close();
    return false;
  }

  /* Reads never wait: MAXDWORD interval with zero totals makes ReadFile()
   * return immediately with whatever is already buffered (COMMTIMEOUTS docs).
   * The session drains the port once per tick. */
  COMMTIMEOUTS timeouts = {};
  timeouts.ReadIntervalTimeout = MAXDWORD;
  timeouts.ReadTotalTimeoutMultiplier = 0;
  timeouts.ReadTotalTimeoutConstant = 0;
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

size_t Serial::read(uint8_t *buffer, size_t capacity) {
  if (!m_isOpen || capacity == 0) {
    return 0;
  }

  DWORD bytes_read = 0;
  if (!ReadFile(m_hSerial, buffer, static_cast<DWORD>(capacity), &bytes_read,
                NULL)) {
    close();
    return 0;
  }
  return bytes_read;
}

bool Serial::reopen() {
  close();
  return open();
}

bool Serial::setBaud(uint32_t baud_rate) {
  m_baud_rate = baud_rate;
  if (!m_isOpen) {
    return true;
  }

  /* The rest of the DCB as open() left it: 8N1, RTS and DTR disabled, so the
   * switch cannot pulse the board's reset lines. */
  DCB dcbSerialParams = {};
  dcbSerialParams.DCBlength = sizeof(dcbSerialParams);
  if (!GetCommState(m_hSerial, &dcbSerialParams)) {
    close();
    return false;
  }
  dcbSerialParams.BaudRate = baud_rate;
  if (!SetCommState(m_hSerial, &dcbSerialParams)) {
    close();
    return false;
  }
  return true;
}
