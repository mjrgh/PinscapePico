# PWMWorker Custom USB HID Interface

## Overview

The PWMWorker firmware uses a Custom USB HID interface instead of WinUSB or CDC serial so that Windows automatically binds the inbox `hidusb.sys` driver without requiring manual driver installation, INF files, or MS OS 2.0 descriptors.

This interface allows Windows host tools (`PicoInstaller` and `SetPWMWorkerAddr`) to discover connected PWMWorker devices, query device information (hardware ID, firmware version, current I2C address), configure the I2C address at runtime, and reboot the device into BOOTSEL mode when running in normal application mode.

## USB & HID Descriptors

| Parameter | Value | Notes |
| --- | --- | --- |
| Vendor ID (VID) | `0x2E8A` | Raspberry Pi |
| Product ID (PID) | `0x000A` | Custom PWMWorker application PID (distinct from BOOTSEL PID `0x0003`) |
| USB Class | `0x03` (HID) | Human Interface Device class (`hidusb.sys` auto-binds on Windows) |
| Usage Page | `0xFF00` | Vendor-defined HID Usage Page |
| Usage | `0x01` | Vendor-defined Usage ID |
| Input Report Size | `64` bytes | Device-to-Host interrupt IN endpoint |
| Output Report Size | `64` bytes | Host-to-Device interrupt OUT endpoint |
| Report ID | `0x00` (None) | Single unnumbered report; Windows HID API prepends `0x00` report ID byte (65-byte buffer on host) |

## Host Discovery & Connection

Windows host tools (`WorkerVendorInterface.cpp` in `PinscapePicoAPI`, `PicoInstaller`, and `SetPWMWorkerAddr`) enumerate devices via standard Windows HID APIs (`HidD_GetHidGuid`, `SetupDiGetClassDevs`, `HidD_GetAttributes`, and `HidD_GetPreparsedData` / `HidP_GetCaps`):

1. Enumerate all active HID device interfaces matching `VID = 0x2E8A` and `PID = 0x000A`.
2. Inspect the HID capabilities (`HIDP_CAPS`) to verify `UsagePage == 0xFF00` and `Usage == 0x01`.
3. Open the device path with `CreateFile` (`GENERIC_READ | GENERIC_WRITE`, `FILE_SHARE_READ | FILE_SHARE_WRITE`) to exchange 64-byte HID reports (`65` bytes including the leading `0x00` Report ID byte required by `WriteFile` and `ReadFile` on Windows).

## Report Protocol & Packet Format

All communication uses fixed 64-byte payload packets (padded with `0x00` for unused bytes).

### Host-to-Device Request (Output Report)

| Byte Offset | Size | Field | Description |
| --- | --- | --- | --- |
| `0` | 1 | `cmd` | Command opcode |
| `1` | 1 | `seq` | Sequence number echoed back in the response for packet matching |
| `2..63` | 62 | `payload` | Command-specific arguments (zero-padded) |

### Device-to-Host Response (Input Report)

| Byte Offset | Size | Field | Description |
| --- | --- | --- | --- |
| `0` | 1 | `cmd` | Echoed command opcode from the request |
| `1` | 1 | `seq` | Echoed sequence number from the request |
| `2` | 1 | `status` | Result status code (`0x00` = Success, non-zero = Error) |
| `3..63` | 61 | `data` | Command-specific response payload (zero-padded) |

### Status Codes

| Code | Name | Meaning |
| --- | --- | --- |
| `0x00` | `STATUS_OK` | Command completed successfully |
| `0x01` | `STATUS_ERR_UNKNOWN_CMD` | Unrecognized command opcode |
| `0x02` | `STATUS_ERR_INVALID_ARG` | Argument out of valid range (e.g., invalid I2C address) |
| `0x03` | `STATUS_ERR_FLASH_WRITE` | Failed to persist configuration to non-volatile flash |

## Supported Commands

### `0x01` — Query Device Info (`CMD_GET_INFO`)

Retrieves the board's unique hardware ID, current I2C slave address, and firmware version.

Request payload: None (bytes `2..63` set to `0x00`).

Response `data` layout (starting at byte `3`):

| Byte Offset | Size | Field | Description |
| --- | --- | --- | --- |
| `3..10` | 8 | `hw_id` | 64-bit unique Pico flash ID (formatted as 16-character hex string, e.g., `4250304232373210`) |
| `11` | 1 | `i2c_addr` | Active 7-bit I2C slave address (`0x08`..`0x77`) |
| `12` | 1 | `ver_major` | Firmware major version |
| `13` | 1 | `ver_minor` | Firmware minor version |
| `14` | 1 | `ver_patch` | Firmware patch version |

### `0x02` — Set I2C Address (`CMD_SET_I2C_ADDR`)

Updates the PWMWorker's 7-bit I2C address in flash and applies it without requiring BOOTSEL mode.

Request `payload` layout (starting at byte `2`):

| Byte Offset | Size | Field | Description |
| --- | --- | --- | --- |
| `2` | 1 | `new_i2c_addr` | New 7-bit I2C address (`0x08` through `0x77`) |
| `3` | 1 | `flags` | Reserved (`0x00`) |

Validation & Response:
* Valid 7-bit I2C addresses are `0x08` to `0x77` (reserved 7-bit ranges `0x00..0x07` and `0x78..0x7F` are rejected with `STATUS_ERR_INVALID_ARG`).
* Response echoes the applied `i2c_addr` at byte `3` when `status == 0x00`.

### `0x03` — Reboot to BOOTSEL (`CMD_REBOOT_BOOTSEL`)

Instructs the PWMWorker firmware to reset into the RP2040 ROM USB mass-storage bootloader (`VID 0x2E8A`, `PID 0x0003`) so `PicoInstaller` can flash updated UF2 firmware.

Request payload: None (bytes `2..63` set to `0x00`).

Response: Sends `STATUS_OK` (`0x00`) immediately before triggering `reset_usb_boot(0, 0)`.

## Firmware & Host Integration Notes

* **Firmware (`PWMWorker`)**: Implemented using TinyUSB HID device callbacks (`tud_hid_get_report_cb` and `tud_hid_set_report_cb`) inside `PWMWorkerTask`, sharing protocol constants via `WorkerVendorInterface.h`.
* **Windows Host (`PinscapePicoAPI` / `PicoInstaller` / `SetPWMWorkerAddr`)**: Implemented in `WorkerVendorInterface.cpp`. Note that on Windows, `WriteFile` and `ReadFile` on a HID handle require a 65-byte buffer where byte `[0]` is `0x00` (the default Report ID) followed by the 64-byte report payload at bytes `[1..64]`.
* **BOOTSEL Fallback**: Both `PicoInstaller` and `SetPWMWorkerAddr` continue to support RP2040 BOOTSEL drives when a board is blank or manually booted with the BOOTSEL button held down.
