// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH

#include "bios_config_service.hpp"
#include "boot_service.hpp"
#include "channel.hpp"
#include "chif_daemon.hpp"
#include "ev_storage.hpp"
#include "health_service.hpp"
#include "mdr_bridge.hpp"
#include "platdef_extract.hpp"
#include "platform_info.hpp"
#include "rom_service.hpp"
#include "smbios_writer.hpp"
#include "smif_service.hpp"
#include "sram_regions.hpp"
#include "trace.hpp"

#include <sys/signalfd.h>
#include <systemd/sd-event.h>

#include <CLI/CLI.hpp>
#include <phosphor-logging/lg2.hpp>
#include <sdbusplus/bus.hpp>
#include <sdbusplus/server/object.hpp>
#include <xyz/openbmc_project/Common/FactoryReset/server.hpp>
#include <xyz/openbmc_project/Common/error.hpp>

#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <utility>

namespace
{
constexpr auto dbusName = "xyz.openbmc_project.Chif";
constexpr auto evStorePath = "/xyz/openbmc_project/chif/ev_store";
constexpr auto evFilePath = "/var/lib/chif/evs.dat";

using FactoryResetObject = sdbusplus::server::object_t<
    sdbusplus::server::xyz::openbmc_project::common::FactoryReset>;

/** @brief Lets other services, for example the CMOS reset, empty the EV
 *         store.
 */
class EvStoreObject : public FactoryResetObject
{
  public:
    EvStoreObject(sdbusplus::bus_t& bus, chif::EvStorage& evStorage) :
        FactoryResetObject(bus, evStorePath), evStorage(evStorage)
    {}

    void reset() override
    {
        lg2::info("EV storage: factory reset requested over D-Bus");
        if (!evStorage.clear())
        {
            throw sdbusplus::error::xyz::openbmc_project::common::
                InternalFailure();
        }
    }

  private:
    chif::EvStorage& evStorage;
};

/** @brief Loads the PlatDef from the host flash and installs it with the I2C
 *         segment map.
 *
 *  The flash does not change while the BMC runs, so this is done once.
 */
void installPlatDef(chif::SmifService& smif, std::optional<uint16_t> serverId)
{
    auto platDef = chif::extractPlatDef(serverId);
    if (platDef.empty())
    {
        lg2::warning("No PlatDef available, I2C proxy and PlatDef queries "
                     "are disabled");
        return;
    }

    smif.setSegmentBusMap(
        chif::buildSegmentBusMap(chif::parseI2cSegments(platDef)));
    smif.setPlatDef(std::move(platDef));
}

/** @brief Handles the signals of the service.
 *
 *  SIGTERM and SIGINT stop the service, SIGUSR1 toggles the packet trace,
 *  SIGUSR2 logs the packet counters.
 */
int onSignal(sd_event_source* source, const struct signalfd_siginfo* si,
             void* userdata)
{
    auto& stats = *static_cast<chif::PacketStats*>(userdata);
    switch (si->ssi_signo)
    {
        case SIGUSR1:
            stats.setTrace(!stats.trace());
            lg2::info("CHIF packet trace {STATE}", "STATE",
                      stats.trace() ? "on" : "off");
            break;
        case SIGUSR2:
            stats.dump();
            break;
        default:
            lg2::info("Received signal {SIG}, stopping", "SIG", si->ssi_signo);
            sd_event_exit(sd_event_source_get_event(source), 0);
            break;
    }
    return 0;
}

} // namespace

int main(int argc, char** argv)
{
    std::string device = "/dev/chif24";
    bool verbose = false;

    CLI::App app{"HPE CHIF service"};
    app.add_option("-d,--device", device, "CHIF device")->capture_default_str();
    app.add_flag("-v,--verbose", verbose,
                 "Log every CHIF packet with a hexdump at debug level");
    app.footer("SIGUSR1 toggles the packet trace, SIGUSR2 logs the packet "
               "counters.");
    CLI11_PARSE(app, argc, argv);

    lg2::info("CHIF service starting, version 1.0.0");

    auto channel = chif::DeviceChannel::open(device);
    if (!channel)
    {
        lg2::error("Failed to open {DEV}: {ERR}", "DEV", device, "ERR",
                   channel.error().message());
        return EXIT_FAILURE;
    }

    sd_event* event = nullptr;
    if (int r = sd_event_default(&event); r < 0)
    {
        lg2::error("Failed to create event loop: {ERR}", "ERR",
                   std::generic_category().message(-r));
        return EXIT_FAILURE;
    }

    auto bus = sdbusplus::bus::new_default();
    bus.attach_event(event, SD_EVENT_PRIORITY_NORMAL);
    bus.request_name(dbusName);

    // Create service components
    chif::SmbiosWriter smbiosWriter;
    chif::MdrBridge mdrBridge(bus);
    auto evSram = chif::findSramDevice();
    if (evSram.empty())
    {
        lg2::warning("No SRAM partition for the EV store, using the file only");
    }
    chif::EvStorage evStorage(evFilePath, evSram);
    if (!evStorage.load())
    {
        lg2::warning("EV storage failed to load, starting with empty store");
    }

    EvStoreObject evStoreObject(bus, evStorage);

    // Boot configuration bridges between D-Bus and the EV store.
    chif::BootService bootService(bus, evStorage);
    chif::BiosConfigService biosConfigService(bus, evStorage);

    // Build daemon and register handlers
    chif::ChifDaemon daemon(std::move(*channel));
    daemon.stats().setTrace(verbose);
    daemon.registerHandler(
        std::make_unique<chif::RomService>(smbiosWriter, &mdrBridge));
    const auto platform = chif::PlatformInfo::read();
    auto smif = std::make_unique<chif::SmifService>(evStorage, platform, &bus);
    installPlatDef(*smif, platform.serverId);
    daemon.registerHandler(std::move(smif));
    daemon.registerHandler(std::make_unique<chif::HealthService>());

    sigset_t ss;
    sigemptyset(&ss);
    for (int sig : {SIGTERM, SIGINT, SIGUSR1, SIGUSR2})
    {
        sigaddset(&ss, sig);
    }
    sigprocmask(SIG_BLOCK, &ss, nullptr);
    for (int sig : {SIGTERM, SIGINT, SIGUSR1, SIGUSR2})
    {
        sd_event_add_signal(event, nullptr, sig, onSignal, &daemon.stats());
    }

    // Run the main event loop (blocks until stopped)
    daemon.run(event);

    bus.detach_event();
    sd_event_unref(event);
    lg2::info("CHIF service exiting");
    return EXIT_SUCCESS;
}
