/*
 * SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Windows serial port (COMx) for esp-serial-flasher.
 *
 * RESET and BOOT are driven through DTR/RTS: the standard esptool auto-reset
 * circuit on USB-UART bridges (CP210x, CH34x, FTDI), or the USB Serial/JTAG
 * peripheral of the ESP32-C3/S3/C6/H2/P4, which is detected from the port's
 * USB VID/PID and handled like esptool's USBJTAGSerialReset (the port is
 * reopened after it re-enumerates).
 *
 *     windows_port_t port = {
 *         .port.ops = &windows_uart_ops,
 *         .device   = "COM10",
 *         .baudrate = 115200,
 *     };
 *     esp_loader_init_serial(&loader, &port.port);
 *
 * MSVC: the library uses __attribute__((packed)); define it away for the
 * library's sources with /FI port/msvc_compat.h (the CMake WINDOWS port does).
 */

#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "esp_loader_io.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    esp_loader_port_t port;     /*!< Embedded port base — pass &port to esp_loader_init_serial() */

    /* Configuration — fill before calling esp_loader_init_serial() */
    const char       *device;   /*!< Port name, e.g. "COM10" */
    uint32_t          baudrate; /*!< Initial baud rate */

    /* Private runtime state — do not access directly */
    void             *_handle;
    bool              _is_usb_jtag;
    uint64_t          _deadline;
    uint32_t          _timeout;
} windows_port_t;

extern const esp_loader_port_ops_t windows_uart_ops;

#ifdef __cplusplus
}
#endif
