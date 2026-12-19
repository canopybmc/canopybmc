// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH

/** @file
 *  @brief Feeds arbitrary packets through the CHIF dispatcher with all
 *         services registered, as the host would.
 */

#include "channel.hpp"
#include "chif_daemon.hpp"
#include "ev_storage.hpp"
#include "health_service.hpp"
#include "mdr_bridge.hpp"
#include "net_config.hpp"
#include "platform_info.hpp"
#include "rom_service.hpp"
#include "smbios_writer.hpp"
#include "smif_service.hpp"

#include <unistd.h>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <system_error>

namespace
{

/** @brief Drops the SMBIOS update notifications. */
class NullConsumer : public chif::SmbiosConsumer
{
  public:
    void smbiosUpdated() override {}
};

/** @brief A channel without a host. The harness calls process() directly. */
class NullChannel : public chif::Channel
{
  public:
    std::expected<size_t, std::error_code> read(
        std::span<uint8_t> /*buf*/) override
    {
        return 0;
    }

    std::expected<void, std::error_code> write(
        std::span<const uint8_t> /*packet*/) override
    {
        return {};
    }
};

struct Harness
{
    Harness() :
        dir(std::filesystem::temp_directory_path() /
            ("chif_fuzz_" + std::to_string(::getpid()))),
        evs(dir / "evs.dat"), smbios(dir / "smbios"),
        daemon(std::make_unique<NullChannel>())
    {
        std::filesystem::create_directories(dir);
        (void)evs.load();
        daemon.registerHandler(
            std::make_unique<chif::RomService>(smbios, consumer));
        daemon.registerHandler(std::make_unique<chif::SmifService>(
            evs,
            chif::PlatformInfo{
                .serverId = 0x249, .serial = "FUZZ", .model = "FUZZ"},
            network));
        daemon.registerHandler(std::make_unique<chif::HealthService>());
    }

    std::filesystem::path dir;
    chif::EvStorage evs;
    chif::SmbiosWriter smbios;
    NullConsumer consumer;
    chif::StaticNetwork network;
    chif::ChifDaemon daemon;
};

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
    static Harness harness;
    harness.daemon.process(std::span(data, size));
    return 0;
}
