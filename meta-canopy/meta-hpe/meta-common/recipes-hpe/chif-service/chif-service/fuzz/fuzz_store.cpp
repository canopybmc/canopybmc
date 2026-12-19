// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH

/** @file
 *  @brief Parses arbitrary data as EV store image, SMBIOS record and SMBIOS
 *         multi-record message.
 */

#include "ev_storage.hpp"
#include "smbios_writer.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
    const std::span input(data, size);

    if (auto entries = chif::EvStorage::parse(input))
    {
        // A parsed image must serialize to one with as many entries.
        auto image = chif::EvStorage::serialize(*entries);
        if (auto again = chif::EvStorage::parse(image);
            !again || again->size() != entries->size())
        {
            __builtin_trap();
        }
    }

    chif::SmbiosWriter writer("/nonexistent");
    writer.addRecord(input);
    writer.addRecords(input);
    return 0;
}
