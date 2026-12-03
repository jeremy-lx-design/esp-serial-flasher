/*
 * SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Unlicense OR CC0-1.0
 */
/* Flash multiple partitions example - Windows serial port

   This example code is in the Public Domain (or CC0 licensed, at your option.)

   Unless required by applicable law or agreed to in writing, this
   software is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR
   CONDITIONS OF ANY KIND, either express or implied.
*/

#include <stdio.h>
#include <stdint.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include "windows_port.h"
#include "esp_loader.h"
#include "example_common.h"

#define DEFAULT_SERIAL_DEVICE  "COM3"
#define DEFAULT_BAUD_RATE      115200
#define HIGHER_BAUD_RATE       460800

static void print_usage(const char *prog)
{
    fprintf(stderr,
            "Usage: %s [OPTIONS] <addr1> <file1> [<addr2> <file2> ...]\n"
            "\n"
            "Options:\n"
            "  -p, --port <device>   Serial device (default: %s)\n"
            "  -b, --baud <rate>     Baud rate     (default: %d)\n"
            "  -n, --no-stub         Use ROM bootloader instead of stub (stub is default)\n"
            "  -h, --help\n"
            "\n"
            "Note: USB JTAG Serial devices (ESP32-C3/S3/C6/H2/P4 native USB) are\n"
            "      detected from the port's USB VID/PID and reset accordingly.\n"
            "\n"
            "Examples:\n"
            "  %s 0x1000 bootloader.bin 0x8000 partition-table.bin 0x10000 app.bin\n"
            "  %s -p COM10 0x0 bootloader.bin 0x8000 partition-table.bin 0x10000 app.bin\n"
            "  %s -p COM4 -b 115200 0x1000 bl.bin\n"
            "  %s -p COM10 --no-stub 0x10000 app.bin\n",
            prog, DEFAULT_SERIAL_DEVICE, DEFAULT_BAUD_RATE, prog, prog, prog, prog);
}

static uint8_t *read_file(const char *path, size_t *out_size)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        fprintf(stderr, "Error: cannot open file '%s'\n", path);
        return NULL;
    }

    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);

    if (len <= 0) {
        fprintf(stderr, "Error: file '%s' is empty or unreadable\n", path);
        fclose(f);
        return NULL;
    }

    uint8_t *buf = malloc((size_t)len);
    if (!buf) {
        fprintf(stderr, "Error: out of memory\n");
        fclose(f);
        return NULL;
    }

    if (fread(buf, 1, (size_t)len, f) != (size_t)len) {
        fprintf(stderr, "Error: could not read file '%s'\n", path);
        free(buf);
        fclose(f);
        return NULL;
    }

    fclose(f);
    *out_size = (size_t)len;
    return buf;
}

int main(int argc, char *argv[])
{
    const char       *device    = DEFAULT_SERIAL_DEVICE;
    uint32_t          baud_rate = DEFAULT_BAUD_RATE;
    bool              use_stub  = true;

    /* Options first, then <addr> <file> pairs (no getopt on Windows) */
    int optind = 1;
    for (; optind < argc && argv[optind][0] == '-'; optind++) {
        const char *opt = argv[optind];
        bool has_value = optind + 1 < argc;
        if ((strcmp(opt, "-p") == 0 || strcmp(opt, "--port") == 0) && has_value) {
            device = argv[++optind];
        } else if ((strcmp(opt, "-b") == 0 || strcmp(opt, "--baud") == 0) && has_value) {
            const char *rate = argv[++optind];
            baud_rate = (uint32_t)strtoul(rate, NULL, 10);
            if (baud_rate == 0) {
                fprintf(stderr, "Invalid baud rate: %s\n", rate);
                return 1;
            }
        } else if (strcmp(opt, "-n") == 0 || strcmp(opt, "--no-stub") == 0) {
            use_stub = false;
        } else if (strcmp(opt, "-h") == 0 || strcmp(opt, "--help") == 0) {
            print_usage(argv[0]);
            return 0;
        } else {
            print_usage(argv[0]);
            return 1;
        }
    }

    /* Remaining args must be <addr> <file> pairs */
    int remaining = argc - optind;
    if (remaining == 0) {
        fprintf(stderr, "Error: no <addr> <file> pairs given.\n\n");
        print_usage(argv[0]);
        return 1;
    }
    if (remaining % 2 != 0) {
        fprintf(stderr, "Error: odd number of remaining arguments — expected <addr> <file> pairs.\n\n");
        print_usage(argv[0]);
        return 1;
    }

    int num_pairs = remaining / 2;
    char **pair_args = argv + optind;

    printf("Serial device : %s\n", device);
    printf("Baud rate     : %" PRIu32 "\n", baud_rate);
    printf("Connect mode  : %s\n", use_stub ? "stub" : "ROM bootloader");

    esp_loader_t loader;

    windows_port_t port = {
        .port.ops = &windows_uart_ops,
        .device   = device,
        .baudrate = baud_rate,
    };

    if (esp_loader_init_serial(&loader, &port.port) != ESP_LOADER_SUCCESS) {
        return 1;
    }

    esp_loader_error_t conn_err;
    if (use_stub) {
        conn_err = connect_to_target_with_stub(&loader, HIGHER_BAUD_RATE);
    } else {
        conn_err = connect_to_target(&loader, HIGHER_BAUD_RATE);
    }
    if (conn_err != ESP_LOADER_SUCCESS) {
        return 1;
    }

    for (int i = 0; i < num_pairs; i++) {
        const char *addr_str = pair_args[i * 2];
        const char *file_path = pair_args[i * 2 + 1];

        char *endptr;
        uint32_t addr = (uint32_t)strtoul(addr_str, &endptr, 0);
        if (*endptr != '\0') {
            fprintf(stderr, "Error: invalid address '%s'\n", addr_str);
            return 1;
        }

        size_t size = 0;
        uint8_t *buf = read_file(file_path, &size);
        if (!buf) {
            return 1;
        }

        printf("\nFlashing '%s' at 0x%" PRIx32 " (%zu bytes)...\n", file_path, addr, size);
        esp_loader_error_t err = flash_binary(&loader, buf, (uint32_t)size, addr);
        free(buf);

        if (err != ESP_LOADER_SUCCESS) {
            fprintf(stderr, "Error: failed to flash '%s'\n", file_path);
            return 1;
        }
    }

    printf("\nAll done! Resetting target...\n");
    esp_loader_reset_target(&loader);
    esp_loader_deinit(&loader);

    return 0;
}
