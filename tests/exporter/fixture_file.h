/* Reads a file of tests/exporter/fixtures/, or any other by its full path. */

#ifndef FIXTURE_FILE_H
#define FIXTURE_FILE_H

#include <unity.h>

#include <cstdint>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

inline std::vector<uint8_t> ReadBytes(const std::string &path) {
	std::ifstream file(path, std::ios::binary);
	TEST_ASSERT_TRUE_MESSAGE(file.is_open(), path.c_str());
	return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

inline std::vector<uint8_t> FixtureBytes(const char *name) {
	return ReadBytes(std::string(EXPORTER_FIXTURES_DIR "/") + name);
}

inline std::string FixtureText(const char *name) {
	const std::vector<uint8_t> bytes = FixtureBytes(name);
	return {bytes.begin(), bytes.end()};
}

#endif /* FIXTURE_FILE_H */
