/*
 * SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "windows_port.h"
#include "esp_loader_io.h"
#include "esp_loader.h"
#include "loader_port_stdio_log.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <setupapi.h>
#include <cfgmgr32.h>
#include <initguid.h>
#include <devguid.h>

#define ESPRESSIF_USB_JTAG_VID 0x303A
#define ESPRESSIF_USB_JTAG_PID 0x1001
#define REOPEN_TIMEOUT_MS      3000

/* ─── helpers ────────────────────────────────────────────────────────────── */

static HANDLE serial_open(const char *device, uint32_t baudrate)
{
    char path[64];
    snprintf(path, sizeof(path), "\\\\.\\%s", device);

    HANDLE h = CreateFileA(path, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        return h;
    }

    DCB dcb = { .DCBlength = sizeof(dcb) };
    GetCommState(h, &dcb);
    dcb.BaudRate      = baudrate;
    dcb.ByteSize      = 8;
    dcb.Parity        = NOPARITY;
    dcb.StopBits      = ONESTOPBIT;
    dcb.fBinary       = TRUE;
    dcb.fParity       = FALSE;
    dcb.fOutxCtsFlow  = FALSE;
    dcb.fOutxDsrFlow  = FALSE;
    dcb.fDtrControl   = DTR_CONTROL_DISABLE; /* opening the port must not reset the target */
    dcb.fRtsControl   = RTS_CONTROL_DISABLE;
    dcb.fOutX         = FALSE;
    dcb.fInX          = FALSE;
    dcb.fAbortOnError = FALSE;
    if (!SetCommState(h, &dcb)) {
        CloseHandle(h);
        return INVALID_HANDLE_VALUE;
    }

    SetupComm(h, 64 * 1024, 64 * 1024);
    PurgeComm(h, PURGE_RXCLEAR | PURGE_TXCLEAR);
    return h;
}

/* True if the port belongs to the USB Serial/JTAG peripheral (VID 303A, PID 1001). */
static bool is_usb_jtag(const char *device)
{
    bool found = false;
    HDEVINFO set = SetupDiGetClassDevsA(&GUID_DEVCLASS_PORTS, NULL, NULL, DIGCF_PRESENT);
    if (set == INVALID_HANDLE_VALUE) {
        return false;
    }

    SP_DEVINFO_DATA d = { .cbSize = sizeof(d) };
    for (DWORD i = 0; !found && SetupDiEnumDeviceInfo(set, i, &d); i++) {
        HKEY key = SetupDiOpenDevRegKey(set, &d, DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_READ);
        if (key == INVALID_HANDLE_VALUE) {
            continue;
        }
        char name[32] = "";
        DWORD len = sizeof(name) - 1, type = 0;
        LONG rc = RegQueryValueExA(key, "PortName", NULL, &type, (BYTE *)name, &len);
        RegCloseKey(key);
        if (rc != ERROR_SUCCESS || _stricmp(name, device) != 0) {
            continue;
        }

        char id[MAX_DEVICE_ID_LEN];
        if (CM_Get_Device_IDA(d.DevInst, id, sizeof(id), 0) == CR_SUCCESS) {
            const char *v = strstr(id, "VID_"), *p = strstr(id, "PID_");
            found = v && p && strtoul(v + 4, NULL, 16) == ESPRESSIF_USB_JTAG_VID &&
                    strtoul(p + 4, NULL, 16) == ESPRESSIF_USB_JTAG_PID;
        }
        break;
    }

    SetupDiDestroyDeviceInfoList(set);
    return found;
}

/*
 * After a USB JTAG Serial device re-enumerates, the port disappears briefly.
 * Close the current handle and poll serial_open() for up to `timeout_ms`.
 */
static esp_loader_error_t wait_for_port_reopen(windows_port_t *p, uint32_t timeout_ms)
{
    if (p->_handle != INVALID_HANDLE_VALUE) {
        CloseHandle(p->_handle);
        p->_handle = INVALID_HANDLE_VALUE;
    }

    ULONGLONG deadline = GetTickCount64() + timeout_ms;
    while (GetTickCount64() < deadline) {
        Sleep(100);
        HANDLE h = serial_open(p->device, p->baudrate);
        if (h != INVALID_HANDLE_VALUE) {
            p->_handle = h;
            return ESP_LOADER_SUCCESS;
        }
    }

    fprintf(stderr, "windows_port: timed out waiting for %s to reappear after USB reset\n", p->device);
    return ESP_LOADER_ERROR_TIMEOUT;
}

/* ─── DTR/RTS ────────────────────────────────────────────────────────────── */

/*
 * DTR asserted → BOOT low, RTS asserted → RESET low (inverting transistors).
 * RTS is set last: usbser.sys applies line changes only on an RTS update, the
 * same reason esptool sets RTS again after DTR on Windows.
 */
static void set_dtr_rts(windows_port_t *p, bool dtr, bool rts)
{
    EscapeCommFunction(p->_handle, dtr ? SETDTR : CLRDTR);
    EscapeCommFunction(p->_handle, rts ? SETRTS : CLRRTS);
}

#define DTR_BOOT_ASSERT    (!SERIAL_FLASHER_BOOT_INVERT)
#define DTR_BOOT_DEASSERT  ( SERIAL_FLASHER_BOOT_INVERT)
#define RTS_RESET_ASSERT   (!SERIAL_FLASHER_RESET_INVERT)
#define RTS_RESET_DEASSERT ( SERIAL_FLASHER_RESET_INVERT)

/* ─── port ops ───────────────────────────────────────────────────────────── */

static esp_loader_error_t windows_port_init(esp_loader_port_t *port)
{
    windows_port_t *p = container_of(port, windows_port_t, port);

    p->_timeout = 0;
    p->_is_usb_jtag = is_usb_jtag(p->device);
    p->_handle = serial_open(p->device, p->baudrate);
    if (p->_handle == INVALID_HANDLE_VALUE) {
        fprintf(stderr, "windows_port: can't open %s (error %lu)\n", p->device, GetLastError());
        return ESP_LOADER_ERROR_FAIL;
    }
    return ESP_LOADER_SUCCESS;
}

static void windows_port_deinit(esp_loader_port_t *port)
{
    windows_port_t *p = container_of(port, windows_port_t, port);

    if (p->_handle != INVALID_HANDLE_VALUE && p->_handle != NULL) {
        CloseHandle(p->_handle);
    }
    p->_handle = INVALID_HANDLE_VALUE;
}

static void windows_enter_bootloader(esp_loader_port_t *port)
{
    windows_port_t *p = container_of(port, windows_port_t, port);

    if (p->_is_usb_jtag) {
        /* esptool USBJTAGSerialReset: BOOT before RESET, release BOOT via (1,1), never (0,0) */
        set_dtr_rts(p, DTR_BOOT_DEASSERT, RTS_RESET_DEASSERT);
        Sleep(SERIAL_FLASHER_RESET_HOLD_TIME_MS);
        set_dtr_rts(p, DTR_BOOT_ASSERT,   RTS_RESET_DEASSERT);
        Sleep(SERIAL_FLASHER_RESET_HOLD_TIME_MS);
        set_dtr_rts(p, DTR_BOOT_ASSERT,   RTS_RESET_ASSERT);
        set_dtr_rts(p, DTR_BOOT_DEASSERT, RTS_RESET_ASSERT);
        Sleep(SERIAL_FLASHER_RESET_HOLD_TIME_MS);
        set_dtr_rts(p, DTR_BOOT_DEASSERT, RTS_RESET_DEASSERT);
        wait_for_port_reopen(p, REOPEN_TIMEOUT_MS);
    } else {
        /* esptool ClassicReset through (1,1) */
        set_dtr_rts(p, DTR_BOOT_DEASSERT, RTS_RESET_DEASSERT);
        set_dtr_rts(p, DTR_BOOT_ASSERT,   RTS_RESET_ASSERT);
        set_dtr_rts(p, DTR_BOOT_DEASSERT, RTS_RESET_ASSERT);
        Sleep(SERIAL_FLASHER_RESET_HOLD_TIME_MS);
        set_dtr_rts(p, DTR_BOOT_ASSERT,   RTS_RESET_DEASSERT);
        Sleep(SERIAL_FLASHER_BOOT_HOLD_TIME_MS);
        set_dtr_rts(p, DTR_BOOT_DEASSERT, RTS_RESET_DEASSERT);
    }

    if (p->_handle != INVALID_HANDLE_VALUE) {
        PurgeComm(p->_handle, PURGE_RXCLEAR); /* discard ROM boot noise before connect */
    }
}

static void windows_reset_target(esp_loader_port_t *port)
{
    windows_port_t *p = container_of(port, windows_port_t, port);

    /* esptool HardReset: pulse RESET low, leave BOOT alone */
    set_dtr_rts(p, DTR_BOOT_DEASSERT, RTS_RESET_ASSERT);
    Sleep(SERIAL_FLASHER_RESET_HOLD_TIME_MS);
    set_dtr_rts(p, DTR_BOOT_DEASSERT, RTS_RESET_DEASSERT);
}

static void windows_start_timer(esp_loader_port_t *port, uint32_t ms)
{
    windows_port_t *p = container_of(port, windows_port_t, port);
    p->_deadline = GetTickCount64() + ms;
}

static uint32_t windows_remaining_time(esp_loader_port_t *port)
{
    windows_port_t *p = container_of(port, windows_port_t, port);
    ULONGLONG now = GetTickCount64();
    return now >= p->_deadline ? 0 : (uint32_t)(p->_deadline - now);
}

static void windows_delay_ms(esp_loader_port_t *port, uint32_t ms)
{
    (void)port;
    Sleep(ms);
}

static esp_loader_error_t windows_change_rate(esp_loader_port_t *port, uint32_t rate)
{
    windows_port_t *p = container_of(port, windows_port_t, port);

    DCB dcb = { .DCBlength = sizeof(dcb) };
    if (!GetCommState(p->_handle, &dcb)) {
        return ESP_LOADER_ERROR_FAIL;
    }
    dcb.BaudRate = rate;
    if (!SetCommState(p->_handle, &dcb)) {
        return ESP_LOADER_ERROR_FAIL;
    }
    p->baudrate = rate;
    return ESP_LOADER_SUCCESS;
}

static void set_timeout(windows_port_t *p, uint32_t ms)
{
    if (ms == p->_timeout) {
        return;
    }
    COMMTIMEOUTS t = {
        .ReadIntervalTimeout       = 0,
        .ReadTotalTimeoutConstant  = ms,
        .WriteTotalTimeoutConstant = ms,
    };
    SetCommTimeouts(p->_handle, &t);
    p->_timeout = ms;
}

static esp_loader_error_t windows_uart_write(esp_loader_port_t *port, const uint8_t *data,
        uint16_t size, uint32_t timeout)
{
    windows_port_t *p = container_of(port, windows_port_t, port);

    if (p->_handle == INVALID_HANDLE_VALUE) {
        return ESP_LOADER_ERROR_FAIL;
    }
    set_timeout(p, timeout ? timeout : 1);
    DWORD written = 0;
    if (!WriteFile(p->_handle, data, size, &written, NULL)) {
        return ESP_LOADER_ERROR_FAIL;
    }
    return written == size ? ESP_LOADER_SUCCESS : ESP_LOADER_ERROR_TIMEOUT;
}

static esp_loader_error_t windows_uart_read(esp_loader_port_t *port, uint8_t *data,
        uint16_t size, uint32_t timeout)
{
    windows_port_t *p = container_of(port, windows_port_t, port);

    if (p->_handle == INVALID_HANDLE_VALUE) {
        return ESP_LOADER_ERROR_FAIL;
    }
    ULONGLONG deadline = GetTickCount64() + timeout;
    DWORD got = 0;
    while (got < size) {
        ULONGLONG now = GetTickCount64();
        if (now >= deadline) {
            return ESP_LOADER_ERROR_TIMEOUT;
        }
        set_timeout(p, (uint32_t)(deadline - now));
        DWORD n = 0;
        if (!ReadFile(p->_handle, data + got, size - got, &n, NULL)) {
            return ESP_LOADER_ERROR_FAIL;
        }
        got += n;
    }
    return ESP_LOADER_SUCCESS;
}

/* ─── port ops vtable ────────────────────────────────────────────────────── */

const esp_loader_port_ops_t windows_uart_ops = {
    .init                     = windows_port_init,
    .deinit                   = windows_port_deinit,
    .enter_bootloader         = windows_enter_bootloader,
    .reset_target             = windows_reset_target,
    .start_timer              = windows_start_timer,
    .remaining_time           = windows_remaining_time,
    .delay_ms                 = windows_delay_ms,
    .log                      = loader_port_stdio_log,
    .log_hex                  = loader_port_stdio_log_hex,
    .change_transmission_rate = windows_change_rate,
    .write                    = windows_uart_write,
    .read                     = windows_uart_read,
};
