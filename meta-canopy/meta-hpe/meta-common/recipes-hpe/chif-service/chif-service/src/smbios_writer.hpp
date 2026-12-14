// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#pragma once

#include "wire.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <vector>

namespace chif
{

/** @brief MDR V2 header written at the start of /var/lib/smbios/smbios2.
 *
 *  Must match MDRSMBIOSHeader of smbios-mdr:
 *  [u8 directory version][u8 MDR type][u32 timestamp][u32 data size].
 */
struct MdrHeader
{
    static constexpr size_t wireSize = 10;

    uint8_t dirVer = 0;
    uint8_t mdrType = 0;
    uint32_t timestamp = 0;
    uint32_t dataSize = 0;

    void encode(wire::ByteWriter& w) const
    {
        w.u8(dirVer).u8(mdrType).u32(timestamp).u32(dataSize);
    }

    static MdrHeader decode(wire::ByteReader& r)
    {
        MdrHeader h;
        h.dirVer = r.u8();
        h.mdrType = r.u8();
        h.timestamp = r.u32();
        h.dataSize = r.u32();
        return h;
    }
};

/** @brief SMBIOS 3.0 Entry Point.
 *
 *  The entry point is 24 bytes long and placed immediately after the MDR
 *  header.
 */
struct Smbios3EntryPoint
{
    static constexpr size_t wireSize = 24;
    static constexpr std::array<uint8_t, 5> anchor = {'_', 'S', 'M', '3', '_'};

    uint8_t checksum = 0;
    uint8_t entryPointLength = wireSize;
    uint8_t smbiosMajor = 0;
    uint8_t smbiosMinor = 0;
    uint8_t smbiosDocrev = 0;
    uint8_t entryPointRevision = 0;
    uint32_t structureTableMaxSize = 0;
    uint64_t structureTableAddress = 0;

    void encode(wire::ByteWriter& w) const
    {
        w.bytes(anchor)
            .u8(checksum)
            .u8(entryPointLength)
            .u8(smbiosMajor)
            .u8(smbiosMinor)
            .u8(smbiosDocrev)
            .u8(entryPointRevision)
            .u8(0) // reserved
            .u32(structureTableMaxSize)
            .u64(structureTableAddress);
    }

    static Smbios3EntryPoint decode(wire::ByteReader& r)
    {
        Smbios3EntryPoint ep;
        r.skip(anchor.size());
        ep.checksum = r.u8();
        ep.entryPointLength = r.u8();
        ep.smbiosMajor = r.u8();
        ep.smbiosMinor = r.u8();
        ep.smbiosDocrev = r.u8();
        ep.entryPointRevision = r.u8();
        r.skip(1);
        ep.structureTableMaxSize = r.u32();
        ep.structureTableAddress = r.u64();
        return ep;
    }

    /** @brief Computes the checksum of the entry point.
     *
     *  @return The checksum that makes all bytes of the encoded entry point
     *          sum to zero modulo 256.
     */
    uint8_t computeChecksum() const;
};

static_assert(wire::Encodable<MdrHeader> && wire::Decodable<MdrHeader>);
static_assert(wire::Encodable<Smbios3EntryPoint> &&
              wire::Decodable<Smbios3EntryPoint>);

/** @name Safety limits for host-provided data
 *  @{
 */
inline constexpr size_t maxSmbiosDataSize = size_t{1024} * 1024; ///< 1 MiB
inline constexpr uint32_t maxRecordsPerMessage = 1000;
/** @} */

/** @brief Accumulates SMBIOS records and writes the final smbios2 file.
 *
 *  The file holds the MDR header, the SMBIOS 3.0 Entry Point and the raw
 *  records.
 */
class SmbiosWriter
{
  public:
    /** @brief Constructs the writer.
     *
     *  @param[in] dir - Directory where the smbios files live.
     */
    explicit SmbiosWriter(std::filesystem::path dir = "/var/lib/smbios");

    /** @brief Begins a new SMBIOS session and clears the stored records. */
    void begin();

    /** @brief Appends one SMBIOS record. */
    void addRecord(std::span<const uint8_t> record);

    /** @brief Appends the SMBIOS records of a ROM multi-record message.
     *
     *  @param[in] message - The message:
     *                       [u32 count] count x ([u16 size][record]).
     */
    void addRecords(std::span<const uint8_t> message);

    /** @brief Writes the smbios2 file.
     *
     *  Constructs the SMBIOS 3.0 Entry Point and the MDR header, and writes
     *  the smbios2 file atomically.
     *
     *  @return true on success.
     */
    bool finalize();

    /** @brief Returns the total size of all stored records. */
    size_t dataSize() const;

    /** @brief Returns the path to the final smbios2 file. */
    std::filesystem::path outputPath() const;

  private:
    /** @brief Returns the directory version of the existing smbios2 file.
     *
     *  Starting from it keeps the version increasing across service
     *  restarts.
     */
    uint8_t previousDirVersion() const;

    std::filesystem::path dir;
    std::vector<uint8_t> records;
    std::optional<uint8_t> directoryVersion;
};

} // namespace chif
