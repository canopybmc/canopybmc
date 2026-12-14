// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH

#include "ev_storage.hpp"
#include "protocol.hpp"
#include "smif_service.hpp"
#include "wire.hpp"

#include <phosphor-logging/lg2.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string_view>

namespace chif
{

namespace
{

constexpr uint32_t code(EvError e)
{
    return static_cast<uint32_t>(e);
}

constexpr uint32_t code(const std::expected<void, EvError>& result)
{
    return code(result ? EvError::success : result.error());
}

std::expected<std::string_view, EvError> readName(wire::ByteReader& reader)
{
    const std::span<const uint8_t> field(reader.bytes(maxEvNameLen));
    if (!reader.ok())
    {
        return std::unexpected(EvError::deviceError);
    }

    if (field.back() != 0)
    {
        return std::unexpected(EvError::nameTooLong);
    }
    return wire::ByteReader(field).fixedString(maxEvNameLen);
}

void writeEv(wire::ByteWriter& w, const EvEntry& ev)
{
    // TODO: clarify with HPE why CQHMEM is static...
    static constexpr std::array<uint8_t, 4> cqhmemData = {
        0x40, 0x60, 0x54, 0x00};

    std::span<const uint8_t> data = ev.data;
    if (ev.name.starts_with("CQHMEM"))
    {
        data = cqhmemData;
    }

    w.u32(code(EvError::success))
        .fixedString(ev.name, maxEvNameLen)
        .u16(static_cast<uint16_t>(data.size()))
        .bytes(data);
}

} // namespace

void SmifService::getEvByIndex(const Request& req, Writer& writer)
{
    wire::ByteReader reader(req.payload);
    const uint32_t index(reader.u32());
    if (!reader.ok())
    {
        writer.u32(code(EvError::deviceError));
        return;
    }

    const std::span<const EvEntry> entries(evStorage.entries());
    if (index >= entries.size())
    {
        lg2::debug("SMIF EV: get index {IDX} -> no such EV", "IDX", index);
        writer.u32(code(EvError::noSuchEv));
        return;
    }

    const auto& entry = entries[index];
    lg2::debug("SMIF EV: get index {IDX} -> {NAME} ({BYTES} bytes)", "IDX",
               index, "NAME", entry.name, "BYTES", entry.data.size());

    writeEv(writer, entry);
}

void SmifService::getEvByName(const Request& req, Writer& writer)
{
    wire::ByteReader reader(req.payload);
    const auto name = readName(reader);

    if (!name)
    {
        writer.u32(code(name.error()));
        return;
    }

    const auto* entry = evStorage.find(*name);
    if (entry == nullptr)
    {
        lg2::debug("SMIF EV: get {NAME} -> no such EV", "NAME", *name);
        writer.u32(code(EvError::noSuchEv));
        return;
    }

    lg2::debug("SMIF EV: get {NAME} -> {BYTES} bytes", "NAME", *name, "BYTES",
               entry->data.size());
    writeEv(writer, *entry);
}

void SmifService::setDeleteEv(const Request& req, Writer& writer)
{
    wire::ByteReader reader(req.payload);
    const uint8_t flags(reader.u8());

    reader.skip(3);
    if (!reader.ok())
    {
        writer.u32(code(EvError::deviceError));
        return;
    }

    if ((flags & evFlagDeleteAll) != 0)
    {
        auto result = evStorage.clear();
        lg2::debug("SMIF EV: delete all -> {RC}", "RC", code(result));
        writer.u32(code(result));
        return;
    }

    if ((flags & (evFlagDelete | evFlagSet)) == 0)
    {
        lg2::debug("SMIF EV: unsupported flags {FLAGS}", "FLAGS", lg2::hex,
                   flags);
        writer.u32(code(EvError::unsupported));
        return;
    }

    const auto name = readName(reader);
    if (!name)
    {
        writer.u32(code(name.error()));
        return;
    }

    if ((flags & evFlagDelete) != 0)
    {
        auto result = evStorage.remove(*name);
        lg2::debug("SMIF EV: delete {NAME} -> {RC}", "NAME", *name, "RC",
                   code(result));
        writer.u32(code(result));
        return;
    }

    const uint16_t size(reader.u16());
    if (!reader.ok())
    {
        writer.u32(code(EvError::deviceError));
        return;
    }

    if (size > maxEvDataSize)
    {
        writer.u32(code(EvError::dataTooLarge));
        return;
    }

    // A set with size 0 deletes the EV, whether it exists or not.
    if (size == 0)
    {
        auto result = evStorage.remove(*name);
        if (!result && result.error() == EvError::noSuchEv)
        {
            result = {};
        }

        lg2::debug("SMIF EV: set {NAME} with size 0 -> {RC}", "NAME", *name,
                   "RC", code(result));
        writer.u32(code(result));
        return;
    }

    const std::span<const uint8_t> data(reader.bytes(size));
    if (!reader.ok())
    {
        writer.u32(code(EvError::deviceError));
        return;
    }
    auto result = evStorage.set(*name, data);
    lg2::debug("SMIF EV: set {NAME} ({BYTES} bytes) -> {RC}", "NAME", *name,
               "BYTES", size, "RC", code(result));
    writer.u32(code(result));
}

void SmifService::evStats(const Request& /*req*/, Writer& writer)
{
    const uint32_t remaining(static_cast<uint32_t>(evStorage.remainingSize()));
    const uint32_t count(static_cast<uint32_t>(evStorage.count()));
    constexpr uint32_t maxSizeKb(
        static_cast<uint32_t>(EvStorage::maxSize() / 1024));

    lg2::debug("SMIF EV: {CNT} EVs stored, {REM} bytes free of {MAX} KiB",
               "CNT", count, "REM", remaining, "MAX", maxSizeKb);
    writer.u32(code(EvError::success)).u32(remaining).u32(count).u32(maxSizeKb);
}

void SmifService::evState(const Request& /*req*/, Writer& writer)
{
    writer.u32(0).u32(1);
}

/** @brief Reports the BIOS image authentication status for Secure Start.
 *
 *  Reports "all authenticated" as required by HPE's reference
 *  implementation, which does not verify anything either.
 */
void SmifService::evAuthStatus(const Request& /*req*/, Writer& writer)
{
    constexpr size_t payloadSize = 124;
    constexpr uint32_t authVersion = 1;
    constexpr uint8_t sideAActive = 0x01;
    constexpr uint8_t authenticated = 0x01;

    writer.u32(0)
        .u32(authVersion)
        .u8(sideAActive)   // ImageAuthBitField
        .u8(authenticated) // SideA
        .u8(authenticated) // SideB
        // RemediationAction (none), ValidatingAgent (BMC), signatures and
        // GUIDs are all zero.
        .zeros(payloadSize - 11);
}

} // namespace chif
