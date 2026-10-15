#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>

// Captures raw framed telemetry packets (exactly what would go out over
// Serial) to a file, tagged with a per-packet timestamp relative to the
// start of the recording. Cross-platform (plain C file I/O) so a session
// can be captured on the same Windows box running the exporter+ACC, then
// replayed later with tools/telemetry_replay.c for repeatable E2E tests
// that don't need a live game session. The file format is in
// libs/protocol/trec_format.h; the workflow in docs/guides/e2e-test-plan.md.
class Recorder {
 public:
  explicit Recorder(const char* path);
  ~Recorder();

  bool isOpen() const;
  bool write(const uint8_t* data, size_t length);

 private:
  FILE* m_file;
  bool m_isOpen;
  uint64_t m_start_ms;
};
