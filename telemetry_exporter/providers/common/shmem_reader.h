#pragma once

#include <iostream>
#include <windows.h>

template <typename T> class SharedMemReader {
private:
  HANDLE m_hMapFile;
  T *m_mapAddr;
  std::wstring mapName;

public:
  SharedMemReader(std::wstring name)
      : m_hMapFile(nullptr), m_mapAddr(nullptr), mapName(name) {}

  bool init() {
    // Idempotent: IGameProvider::Connect() may be called more than once (e.g.
    // autodetection probes a provider before main adopts it), and re-opening
    // here would leak the previous handle and view.
    if (m_mapAddr != nullptr) {
      return true;
    }

    m_hMapFile = OpenFileMappingW(FILE_MAP_READ, FALSE, mapName.c_str());
    if (m_hMapFile == nullptr) {
      return false;
    }

    m_mapAddr = (T *)MapViewOfFile(m_hMapFile, FILE_MAP_READ, 0, 0, sizeof(T));
    if (m_mapAddr == nullptr) {
      CloseHandle(m_hMapFile);
      m_hMapFile = nullptr;
      return false;
    }

    return true;
  }

  const T *data() const { return m_mapAddr; }

  ~SharedMemReader() {
    if (m_mapAddr) {
      UnmapViewOfFile(m_mapAddr);
    }
    if (m_hMapFile) {
      CloseHandle(m_hMapFile);
    }
  }
};