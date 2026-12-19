// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH

/** @file
 *  @brief Parses arbitrary data as host flash, PlatDef bundle, table and
 *         records.
 */

#include "flash.hpp"
#include "platdef_extract.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
    const std::span input(data, size);

    const chif::SpanFlash rom(input);
    (void)chif::extractPlatDef(rom, 0x249);

    const auto table = chif::selectPlatDefBundle(input, 0x249);
    const auto records = chif::decompressPlatDef(table);
    (void)chif::parseI2cSegments(records);
    (void)chif::parseI2cSegments(input);
    return 0;
}
