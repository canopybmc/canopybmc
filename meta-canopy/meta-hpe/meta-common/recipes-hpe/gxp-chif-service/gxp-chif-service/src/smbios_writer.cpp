// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#include "smbios_writer.hpp"

#include "wire.hpp"

#include <phosphor-logging/lg2.hpp>
#include <stdplus/fd/atomic.hpp>
#include <stdplus/fd/ops.hpp>

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <ios>
#include <numeric>
#include <span>
#include <system_error>
#include <utility>

namespace chif
{

uint8_t Smbios3EntryPoint::computeChecksum() const
{
    Smbios3EntryPoint ep = *this;
    ep.checksum = 0;
    std::array<uint8_t, wireSize> raw{};
    wire::ByteWriter w(raw);
    w << ep;
    const auto sum = std::accumulate(
        raw.begin(), raw.end(), uint8_t{0},
        [](uint8_t a, uint8_t b) { return static_cast<uint8_t>(a + b); });
    return static_cast<uint8_t>(-sum);
}

SmbiosWriter::SmbiosWriter(std::filesystem::path dir) : dir(std::move(dir)) {}

void SmbiosWriter::begin()
{
    records.clear();
    lg2::info("SMBIOS reception started");
}

void SmbiosWriter::addRecord(std::span<const uint8_t> blob)
{
    wire::ByteReader r(blob);
    auto count = r.u32();
    if (!r.ok())
    {
        lg2::warning("SMBIOS blob of {SIZE} bytes is too short", "SIZE",
                     blob.size());
        return;
    }

    if (count > maxRecordsPerBlob)
    {
        lg2::warning("Blob record count {CNT} exceeds limit {MAX}, capping",
                     "CNT", count, "MAX", maxRecordsPerBlob);
        count = maxRecordsPerBlob;
    }

    for (uint32_t i = 0; i < count; i++)
    {
        const auto size = r.u16();
        const auto record = r.bytes(size);
        if (!r.ok() || size == 0)
        {
            lg2::debug("SMBIOS blob ends after {CNT} of {TOTAL} records", "CNT",
                       i, "TOTAL", count);
            break;
        }

        if (records.size() + size > maxSmbiosDataSize)
        {
            lg2::warning("SMBIOS data limit reached ({MAX} bytes), "
                         "discarding further records",
                         "MAX", maxSmbiosDataSize);
            break;
        }

        lg2::debug("SMBIOS record type {TYPE}, {SIZE} bytes", "TYPE", record[0],
                   "SIZE", size);
        records.insert(records.end(), record.begin(), record.end());
    }
}

size_t SmbiosWriter::dataSize() const
{
    return records.size();
}

std::filesystem::path SmbiosWriter::outputPath() const
{
    return dir / "smbios2";
}

uint8_t SmbiosWriter::previousDirVersion() const
{
    std::ifstream in(outputPath(), std::ios::binary);
    std::array<char, 1> version{};
    if (!in.read(version.data(), version.size()))
    {
        return 0;
    }
    return static_cast<uint8_t>(version[0]);
}

bool SmbiosWriter::finalize()
{
    if (records.empty())
    {
        lg2::warning("SMBIOS finalize called with no records");
        return false;
    }

    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec)
    {
        lg2::error("Failed to create SMBIOS directory {DIR}: {ERR}", "DIR",
                   dir.string(), "ERR", ec.message());
        return false;
    }

    Smbios3EntryPoint ep;
    ep.smbiosMajor = 3;
    ep.smbiosMinor = 3;
    ep.entryPointRevision = 0x01;
    ep.structureTableMaxSize = static_cast<uint32_t>(records.size());
    // structureTableAddress is not used by the file-based smbios-mdr.
    ep.checksum = ep.computeChecksum();

    if (!directoryVersion)
    {
        directoryVersion = previousDirVersion();
    }
    const auto version = static_cast<uint8_t>(*directoryVersion + 1);

    const auto now = std::chrono::system_clock::now().time_since_epoch();
    const MdrHeader mdr{
        .dirVer = version,
        .mdrType = 2,
        .timestamp = static_cast<uint32_t>(
            std::chrono::duration_cast<std::chrono::seconds>(now).count()),
        .dataSize =
            static_cast<uint32_t>(Smbios3EntryPoint::wireSize + records.size()),
    };

    std::array<uint8_t, MdrHeader::wireSize + Smbios3EntryPoint::wireSize>
        header{};
    wire::ByteWriter w(header);
    w << mdr << ep;

    try
    {
        stdplus::fd::AtomicWriter file(outputPath(), 0644);
        stdplus::fd::writeExact(file, header);
        stdplus::fd::writeExact(file, records);
        file.commit();
    }
    catch (const std::exception& e)
    {
        lg2::error("Failed to write {PATH}: {ERR}", "PATH",
                   outputPath().string(), "ERR", e.what());
        return false;
    }
    directoryVersion = version;

    lg2::info("SMBIOS data written: {SIZE} bytes, dir_version={VER}", "SIZE",
              header.size() + records.size(), "VER", version);
    return true;
}

} // namespace chif
