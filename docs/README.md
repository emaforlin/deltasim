# Docs

`docs/` describes how the system works **today**. A plan for a change (its functional
and technical spec, the requirements, the decisions still open) goes in the GitHub issue,
written with the issue templates in `.github/ISSUE_TEMPLATE/`. When the change lands,
whatever stays true about the design moves here, and the issue keeps the history.

| Folder | What goes there |
|---|---|
| [`architecture/`](architecture/) | How a part of the system works and why: contracts, threads and locks, decisions. Code comments link here. |
| [`guides/`](guides/) | How to do something: add a widget type, run the E2E tests, the coding rules. |
| [`investigations/`](investigations/) | A root-cause write-up of a hardware or platform problem that other code still depends on. |
| [`test-reports/`](test-reports/) | One file per E2E test session, from `TEMPLATE.md`. |

## Index

- [architecture/data-flow.html](architecture/data-flow.html): the telemetry path from game to LCD (open in a browser).
- [architecture/device-certificate.md](architecture/device-certificate.md): the check of the 108-byte device certificate (`libs/license`): its order and results, the compiled-in keys, the factory MAC, the golden vectors and the board self-test image.
- [architecture/firmware-update.md](architecture/firmware-update.md): the XFER bulk transfer and update mode that write a signed image into the inactive OTA slot, and the exporter's `update-fw` that sends it.
- [architecture/nvs-storage.md](architecture/nvs-storage.md): the NVS partition, the device certificate kept in it (`libs/cert_store`), why the firmware never erases it, the boot log and the power-cut test image.
- [architecture/preflight-image.md](architecture/preflight-image.md): the diagnostic image a customer flashes to know whether the board is the supported one: its checks, its serial line, its flash layout and the guard that keeps it from touching an eFuse.
- [architecture/skin-switch.md](architecture/skin-switch.md): runtime skin switching, boot skin, rollback and error screen.
- [architecture/skin-widgets.md](architecture/skin-widgets.md): every widget's keys and behaviour in `skin.json`, the colors, the binding keys and the `electronics.flags` bits.
- [guides/adding-a-binding.md](guides/adding-a-binding.md): a new binding key, from the game to the widget and the editor.
- [guides/adding-a-widget-type.md](guides/adding-a-widget-type.md): a new widget type, from `skin.json` to render callback.
- [guides/e2e-test-plan.md](guides/e2e-test-plan.md): test levels L0–L4, the case catalog and how to report.
- [guides/esp-idf-rules.md](guides/esp-idf-rules.md): coding rules for `fw/` and `libs/`, imported by `CLAUDE.md`.
- [guides/publishing-firmware.md](guides/publishing-firmware.md): building, signing and publishing a firmware version for users with `tools/release_fw.py`: the four commands, the manifest, the release key and the AWS profile, and what to do about a bad release.
- [investigations/lcd-boot-investigation.md](investigations/lcd-boot-investigation.md): RGB LCD desync from PSRAM contention, and the boot sequence that avoids it.
- [test-reports/TEMPLATE.md](test-reports/TEMPLATE.md): the report template.
