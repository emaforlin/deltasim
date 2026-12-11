# Licence golden vectors

`golden-vectors.json` is a byte-for-byte copy of deltasim-web's device certificate
vectors (#146), made with the public test key:

- repository: `emaforlin/deltasim-web`
- path: `src/lib/device-certificate/golden-vectors.json`
- commit: `480bfb4ca92f0324c9d8bfc4fec4784909dcf13a`
- sha256: `d9cf95dfdff6ade2d316083c388a8b91d9363e1c5f2ae36e478ead9443ff58b9`

It is the reference for `libs/license`'s host tests (`test_license_vectors`) and for the
board's `FW_LICENSE_SELFTEST` image. `libs/license/vectors/license_vectors.cmake` turns it
into a C table at configure time; nothing generated is committed.

JSON has no comments, so this file says what the JSON cannot. Do not reformat the JSON.

To refresh it, copy the new file whole from deltasim-web and update the commit and the
sha256 above. deltasim-web regenerates every signature on each run, so never edit one by
hand.
