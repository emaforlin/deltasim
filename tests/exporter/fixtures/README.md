# Signed firmware fixtures

For `test_firmware_signature.cpp` and `test_firmware_download.cpp`:

- `signed.fw` and `signed_other.fw`: the same 4096-byte image, `make_image(4096)` in
  `test_firmware_download.cpp`, signed by ESP-IDF's `espsecure.py` with two throwaway keys.
- `signed.pub.pem` and `signed_other.pub.pem`: the public halves of those keys. The
  private halves were deleted.

To make a pair again, with `image.fw` the unsigned image and the key outside the repository:

```bash
espsecure.py generate_signing_key --version 2 --scheme rsa3072 <dir>/key.pem
espsecure.py extract_public_key --version 2 --keyfile <dir>/key.pem signed.pub.pem
espsecure.py sign_data --version 2 --keyfile <dir>/key.pem --output signed.fw image.fw
```
