/*
 * SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Lets MSVC build the library (forced include, /FI). Every packed protocol
 * struct is naturally aligned, so it has the same layout without packing;
 * only the packed enums grow, and they never go on the wire (the structs
 * carry commands and errors as uint8_t).
 */
#pragma once

#ifdef _MSC_VER
#define __attribute__(x)
#define _CRT_SECURE_NO_WARNINGS
#endif
