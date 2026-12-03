/*
 * SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

/*
 * Packed protocol structures on every supported compiler.
 *
 * GCC and Clang take the attribute on each type; MSVC has no packed attribute
 * and packs with #pragma pack instead, so wrap the packed declarations in
 * ESP_LOADER_PACK_BEGIN / ESP_LOADER_PACK_END as well:
 *
 *     ESP_LOADER_PACK_BEGIN
 *     typedef struct ESP_LOADER_PACKED {
 *         ...
 *     } my_command_t;
 *     ESP_LOADER_PACK_END
 *
 * Packed enums stay int-sized on MSVC. They are never part of a wire structure
 * (commands and errors travel as uint8_t fields), so this is harmless.
 */
#if defined(_MSC_VER) && !defined(__clang__)
#define ESP_LOADER_PACKED
#define ESP_LOADER_PACK_BEGIN __pragma(pack(push, 1))
#define ESP_LOADER_PACK_END   __pragma(pack(pop))
#else
#define ESP_LOADER_PACKED     __attribute__((packed))
#define ESP_LOADER_PACK_BEGIN
#define ESP_LOADER_PACK_END
#endif
