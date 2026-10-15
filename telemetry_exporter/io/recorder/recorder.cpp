#include "recorder.h"

#include <chrono>
#include <cstring>

// .trec file format (all integers little-endian, native on the platforms
// this runs/replays on):
//   header: "TREC" (4B) + version (1B) + reserved (3B)           = 8B
//   entry*: timestamp_ms (u32, relative to first entry) + length (u16)
//           + raw framed packet bytes (length)
namespace {

uint64_t NowMs() {
  using namespace std::chrono;
  return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

constexpr char kMagic[4] = {'T', 'R', 'E', 'C'};
constexpr uint8_t kFormatVersion = 1;

}  // namespace

Recorder::Recorder(const char* path) : m_file(nullptr), m_isOpen(false), m_start_ms(0) {
  m_file = fopen(path, "wb");
  if (!m_file) {
    return;
  }

  uint8_t header[8] = {0};
  std::memcpy(header, kMagic, sizeof(kMagic));
  header[4] = kFormatVersion;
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
  if (!m_isOpen || length == 0 || length > 0xFFFF) {
    return false;
  }

  uint32_t t_ms = static_cast<uint32_t>(NowMs() - m_start_ms);
  uint16_t len = static_cast<uint16_t>(length);

  uint8_t entry_header[6];
  std::memcpy(&entry_header[0], &t_ms, sizeof(t_ms));
  std::memcpy(&entry_header[4], &len, sizeof(len));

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
