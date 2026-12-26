// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH

#include "bios_config_service.hpp"
#include "boot_service.hpp"
#include "channel.hpp"
#include "chif_daemon.hpp"
#include "ev_storage.hpp"
#include "health_service.hpp"
#include "mdr_bridge.hpp"
#include "net_config.hpp"
#include "platdef_extract.hpp"
#include "platform_info.hpp"
#include "rom_service.hpp"
#include "smbios_writer.hpp"
#include "smif_service.hpp"
#include "sram_regions.hpp"
#include "trace.hpp"
#include "unique_fd.hpp"

#include <sys/signalfd.h>
#include <unistd.h>

#include <CLI/CLI.hpp>
#include <phosphor-logging/lg2.hpp>
#include <sdbusplus/async.hpp>
#include <xyz/openbmc_project/Common/FactoryReset/aserver.hpp>
#include <xyz/openbmc_project/Common/error.hpp>

#include <csignal>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace
{
constexpr auto dbusName = "xyz.openbmc_project.Chif";
constexpr auto evStorePath = "/xyz/openbmc_project/chif/ev_store";
constexpr auto evFilePath = "/var/lib/chif/evs.dat";

template <typename Instance>
using FactoryResetServer =
    sdbusplus::aserver::xyz::openbmc_project::common::FactoryReset<Instance>;

/** @brief Lets other services, for example the CMOS reset, empty the EV
 *         store.
 */
class EvStoreObject : public FactoryResetServer<EvStoreObject>
{
  public:
    EvStoreObject(sdbusplus::async::context& ctx, chif::EvStorage& evStorage) :
        FactoryResetServer<EvStoreObject>(ctx, evStorePath),
        evStorage(evStorage)
    {}

    // The name is given by the sdbusplus async server.
    // NOLINTNEXTLINE(readability-identifier-naming)
    void method_call(reset_t /*method*/)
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

/** @brief Handles requests whenever the CHIF device has packets pending.
 *
 *  At most a batch of packets is handled per wakeup, so a flood of requests
 *  cannot starve D-Bus and signal handling.
 *
 *  @param[in] ctx - The async context.
 *  @param[in] daemon - The dispatcher that reads and answers the packets.
 *  @param[in] fd - The pollable file descriptor of the CHIF device.
 */
sdbusplus::async::task<> servePackets(sdbusplus::async::context& ctx,
                                      chif::ChifDaemon& daemon, int fd)
{
    constexpr size_t maxBatch = 16;
    sdbusplus::async::fdio io(ctx, fd);
    while (!ctx.stop_requested())
    {
        co_await io.next();
        for (size_t i = 0; i < maxBatch && daemon.pump(); ++i)
        {}
    }
}

/** @brief Handles the signals of the service.
 *
 *  SIGTERM and SIGINT stop the service, SIGUSR1 toggles the packet trace,
 *  SIGUSR2 logs the packet counters. The signals are blocked and read from
 *  a signalfd, so they are handled in the event loop.
 *
 *  sdbusplus cannot cancel a pending fdio or match await, so a stop request
 *  would wait for the next CHIF packet or D-Bus signal. The service exits
 *  right away instead: every change to the EV store and the SMBIOS file is
 *  written and synced before the CHIF reply, so there is nothing to flush.
 *
 *  @param[in] ctx - The async context.
 *  @param[in] stats - The packet statistics and trace switch.
 *  @param[in] sigFd - The signalfd from blockSignals().
 */
sdbusplus::async::task<> handleSignals(sdbusplus::async::context& ctx,
                                       chif::PacketStats& stats,
                                       const chif::UniqueFd& sigFd)
{
    sdbusplus::async::fdio io(ctx, sigFd.get());
    while (!ctx.stop_requested())
    {
        co_await io.next();

        signalfd_siginfo info{};
        while (::read(sigFd.get(), &info, sizeof(info)) == sizeof(info))
        {
            switch (info.ssi_signo)
            {
                case SIGTERM:
                case SIGINT:
                    lg2::info("Received signal {SIG}, exiting", "SIG",
                              info.ssi_signo);
                    std::_Exit(EXIT_SUCCESS);
                case SIGUSR1:
                    stats.setTrace(!stats.trace());
                    lg2::info("CHIF packet trace {STATE}", "STATE",
                              stats.trace() ? "on" : "off");
                    break;
                case SIGUSR2:
                    stats.dump();
                    break;
                default:
                    break;
            }
        }
    }
}

/** @brief Blocks the signals the service handles and opens a signalfd for
 *         them.
 *
 *  @return The signalfd, or an invalid descriptor on failure.
 */
chif::UniqueFd blockSignals()
{
    sigset_t set{};
    sigemptyset(&set);
    for (int sig : {SIGTERM, SIGINT, SIGUSR1, SIGUSR2})
    {
        sigaddset(&set, sig);
    }
    if (sigprocmask(SIG_BLOCK, &set, nullptr) != 0)
    {
        return {};
    }
    return chif::UniqueFd(::signalfd(-1, &set, SFD_NONBLOCK | SFD_CLOEXEC));
}

} // namespace

int main(int argc, char** argv)
{
    std::string device = "/dev/chif24";
    bool verbose = false;

    CLI::App app{"HPE CHIF service"};
    app.add_option("-d,--device", device, "CHIF device")->capture_default_str();
    app.add_flag("-v,--verbose", verbose,
                 "Log every CHIF packet with a hexdump");
    app.footer("SIGUSR1 toggles the packet trace, SIGUSR2 logs the packet "
               "counters.");
    CLI11_PARSE(app, argc, argv);

    lg2::info("CHIF service starting, version 1.0.0");

    auto sigFd = blockSignals();
    if (!sigFd)
    {
        lg2::error("Failed to set up signal handling");
        return EXIT_FAILURE;
    }

    auto channel = chif::DeviceChannel::open(device);
    if (!channel)
    {
        lg2::error("Failed to open {DEV}: {ERR}", "DEV", device, "ERR",
                   channel.error().message());
        return EXIT_FAILURE;
    }
    const int chifFd = (*channel)->pollFd();

    sdbusplus::async::context ctx;

    chif::SmbiosWriter smbiosWriter;
    chif::MdrBridge mdrBridge(ctx);
    chif::NetworkCache network(ctx, "eth0");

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

    EvStoreObject evStoreObject(ctx, evStorage);

    // Boot configuration bridges between D-Bus and the EV store.
    chif::BootService bootService(ctx, evStorage);
    chif::BiosConfigService biosConfigService(ctx, evStorage);

    chif::ChifDaemon daemon(std::move(*channel));
    daemon.stats().setTrace(verbose);
    daemon.registerHandler(
        std::make_unique<chif::RomService>(smbiosWriter, mdrBridge));
    const auto platform = chif::PlatformInfo::read();
    auto smif =
        std::make_unique<chif::SmifService>(evStorage, platform, network);
    installPlatDef(*smif, platform.serverId);
    smif->setHostEventLog(ctx, daemon);
    daemon.registerHandler(std::move(smif));
    daemon.registerHandler(std::make_unique<chif::HealthService>());

    ctx.spawn(network.run());
    ctx.spawn(bootService.run());
    ctx.spawn(biosConfigService.run());
    ctx.spawn(servePackets(ctx, daemon, chifFd));
    ctx.spawn(handleSignals(ctx, daemon.stats(), sigFd));

    ctx.request_name(dbusName);
    lg2::info("CHIF service ready on {DEV}", "DEV", device);
    ctx.run();
    return EXIT_SUCCESS;
}
