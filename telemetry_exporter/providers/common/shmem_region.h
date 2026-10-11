#pragma once

#include <windows.h>

#include <cstdint>
#include <string>

/**
 * Read-only view over a shared-memory region whose size is not known at compile
 * time.
 *
 * This is the counterpart of SharedMemReader<T> (shmem_reader.cpp): that one maps
 * exactly sizeof(T) bytes, which is all a game like ACC needs because its blocks
 * are fixed structs. iRacing instead publishes a single region whose real length
 * is only discoverable by reading the header that lives at its start, so the view
 * has to cover the whole mapping.
 *
 * Passing 0 as the dwNumberOfBytesToMap argument of MapViewOfFile maps from the
 * given offset to the end of the section, which is what we want here.
 */
class SharedMemRegion {
   public:
    explicit SharedMemRegion(std::wstring name)
        : m_hMapFile(nullptr), m_base(nullptr), m_name(std::move(name)) {}

    SharedMemRegion(const SharedMemRegion&) = delete;
    SharedMemRegion& operator=(const SharedMemRegion&) = delete;

    ~SharedMemRegion() { close(); }

    /* Idempotent: a second call on an already-mapped region is a no-op, so callers
     * can retry init() every tick while waiting for the game to start without
     * leaking handles. */
    bool init() {
        if (m_base != nullptr) {
            return true;
        }

        m_hMapFile = OpenFileMappingW(FILE_MAP_READ, FALSE, m_name.c_str());
        if (m_hMapFile == nullptr) {
            return false;
        }

        m_base = static_cast<const uint8_t*>(MapViewOfFile(m_hMapFile, FILE_MAP_READ, 0, 0, 0));
        if (m_base == nullptr) {
            CloseHandle(m_hMapFile);
            m_hMapFile = nullptr;
            return false;
        }

        return true;
    }

    void close() {
        if (m_base) {
            UnmapViewOfFile(m_base);
            m_base = nullptr;
        }
        if (m_hMapFile) {
            CloseHandle(m_hMapFile);
            m_hMapFile = nullptr;
        }
    }

    bool isMapped() const { return m_base != nullptr; }

    /* nullptr until init() succeeds. Like SharedMemReader::data(), this performs no
     * staleness check — the caller owns validating whatever lives at the base. */
    const uint8_t* base() const { return m_base; }

   private:
    HANDLE m_hMapFile;
    const uint8_t* m_base;
    std::wstring m_name;
};
