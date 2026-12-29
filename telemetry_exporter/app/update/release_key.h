/**
 * @file release_key.h
 * @brief The public key a downloaded firmware must be signed with (#224).
 *
 * CMake compiles in fw/release_key.pub.pem, or the file EXPORTER_RELEASE_KEY names.
 */

#ifndef RELEASE_KEY_H
#define RELEASE_KEY_H

extern const char* const kReleaseKeyPem;

#endif /* RELEASE_KEY_H */
