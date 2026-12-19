// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH

/** @file
 *  @brief Parses arbitrary payloads of the host event commands 0x0146 and
 *         0x0148.
 *
 *  The first byte selects the command, the rest is the payload. Every
 *  parsed event is described and turned into the AdditionalData of its log
 *  entry, which runs the decoders of the registry. The payload is also sent
 *  to a SMIF service without an event log, which must reply right away. The
 *  input is also parsed as a log entry path.
 */

#include "ev_storage.hpp"
#include "host_event.hpp"
#include "host_event_registry.hpp"
#include "net_config.hpp"
#include "platform_info.hpp"
#include "protocol.hpp"
#include "smif_event_log.hpp"
#include "smif_service.hpp"

#include <unistd.h>

#include <sdbusplus/message/native_types.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>

namespace
{

struct Harness
{
    Harness() :
        dir(std::filesystem::temp_directory_path() /
            ("chif_fuzz_event_" + std::to_string(::getpid()))),
        evs(dir / "evs.dat"), smif(evs, chif::PlatformInfo{}, network)
    {}

    std::filesystem::path dir;
    chif::EvStorage evs;
    chif::StaticNetwork network;
    chif::SmifService smif;
    std::array<uint8_t, chif::maxPacketSize> reply{};
};

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
    static Harness harness;
    const std::span input(data, size);

    // Viewing bytes as characters is allowed by the aliasing rules.
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    (void)chif::logEntryId(sdbusplus::object_path(
        std::string(reinterpret_cast<const char*>(data), size)));

    if (input.empty() || input.size() > chif::maxPayloadSize + 1)
    {
        return 0;
    }
    const bool modify = (input[0] & 1) != 0;
    const auto payload = input.subspan(1);

    auto quick = modify ? chif::parseQuickModify(payload)
                        : chif::parseQuickAdd(payload);
    if (quick)
    {
        if (quick->event.data.size() > chif::maxHostEventData)
        {
            __builtin_trap();
        }
        (void)chif::describeHostEvent(quick->event);
        (void)chif::hostEventAdditionalData(
            quick->event,
            modify ? std::optional<uint32_t>(quick->number) : std::nullopt);
    }

    const chif::Request req{
        .header = {.size = static_cast<uint16_t>(
                       chif::Header::wireSize + payload.size()),
                   .command = modify ? chif::smifCmdQuickModifyEvent
                                     : chif::smifCmdQuickAddEvent,
                   .serviceId = chif::smifServiceId},
        .payload = payload,
    };
    auto result = harness.smif.handle(req, harness.reply);
    if (!result || *result != chif::Header::wireSize + (modify ? 2 : 6))
    {
        __builtin_trap();
    }
    return 0;
}
