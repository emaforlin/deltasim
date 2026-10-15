#include "recorder.h"

#include <chrono>

#include "trec_format.h"

namespace {

uint64_t NowMs() {
  using namespace std::chrono;
  return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

}  // namespace

Recorder::Recorder(const char* path) : m_file(nullptr), m_isOpen(false), m_start_ms(0) {
  m_file = fopen(path, "wb");
  if (!m_file) {
    return;
  }

  uint8_t header[TREC_FILE_HEADER_SIZE];
  trec_encode_file_header(header);
  if (fwrite(header, 1, sizeof(header), m_file) != sizeof(header)) {
    fclose(m_file);
    m_file = nullptr;
    return;
  }

  m_start_ms = NowMs();
  m_isOpen = true;
}

Recorder::~Recorder() {
  if (m_file) {
    fclose(m_file);
  }
}

bool Recorder::isOpen() const { return m_isOpen; }

bool Recorder::write(const uint8_t* data, size_t length) {
  if (!m_isOpen || length == 0 || length > TREC_MAX_ENTRY_LEN) {
    return false;
  }

  uint32_t t_ms = static_cast<uint32_t>(NowMs() - m_start_ms);

  uint8_t entry_header[TREC_ENTRY_HEADER_SIZE];
  trec_encode_entry_header(entry_header, t_ms, static_cast<uint16_t>(length));

  if (fwrite(entry_header, 1, sizeof(entry_header), m_file) != sizeof(entry_header)) {
    return false;
  }
  if (fwrite(data, 1, length, m_file) != length) {
    return false;
  }

  // Flush per packet: recordings are captured live during a driving
  // session, and losing the tail end to a crash/kill would waste the run.
  fflush(m_file);
  return true;
}
