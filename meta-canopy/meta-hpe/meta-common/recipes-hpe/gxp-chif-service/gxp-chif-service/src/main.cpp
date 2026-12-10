// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH

#include "bios_config_service.hpp"
#include "boot_service.hpp"
#include "chif_daemon.hpp"
#include "ev_storage.hpp"
#include "health_service.hpp"
#include "mdr_bridge.hpp"
#include "packet.hpp"
#include "platdef_extract.hpp"
#include "rom_service.hpp"
#include "smbios_writer.hpp"
#include "smif_service.hpp"
#include "sram_regions.hpp"

#include <fcntl.h>
#include <sys/signalfd.h>
#include <sys/types.h>
#include <systemd/sd-event.h>
#include <unistd.h>

#include <phosphor-logging/lg2.hpp>
#include <sdbusplus/bus.hpp>
#include <sdbusplus/bus/match.hpp>
#include <sdbusplus/message.hpp>
#include <sdbusplus/server/object.hpp>
#include <xyz/openbmc_project/Common/FactoryReset/server.hpp>
#include <xyz/openbmc_project/Common/error.hpp>

#include <cerrno>
#include <csignal>
#include <cstdint>
#include <cstring>
#include <memory>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

namespace
{
constexpr auto chifDevice = "/dev/chif24";
constexpr auto dbusName = "xyz.openbmc_project.GxpChif";
constexpr auto inventoryPathPrefix = "/xyz/openbmc_project/inventory/";
constexpr auto evStorePath = "/xyz/openbmc_project/chif/ev_store";

using FactoryResetObject = sdbusplus::server::object_t<
    sdbusplus::server::xyz::openbmc_project::common::FactoryReset>;

// Lets other services, e.g. the CMOS reset, empty the EV store.
class EvStoreObject : public FactoryResetObject
{
  public:
    EvStoreObject(sdbusplus::bus_t& bus, chif::EvStorage& evStorage) :
        FactoryResetObject(bus, evStorePath), evStorage_(evStorage)
    {}

    void reset() override
    {
        lg2::info("EV storage: factory reset requested over D-Bus");
        if (!evStorage_.deleteAll())
        {
            throw sdbusplus::error::xyz::openbmc_project::common::
                InternalFailure();
        }
    }

  private:
    chif::EvStorage& evStorage_;
};

std::vector<uint8_t> loadPlatDef(sdbusplus::bus_t& bus)
{
    auto platformId = chif::readPlatformId(bus);
    if (!platformId)
    {
        return {};
    }

    return chif::extractPlatDef(platformId);
}

// Returns true once the PlatDef and the segment map are in place.
bool installPlatDef(sdbusplus::bus_t& bus, chif::SmifService& smif)
{
    auto platDef = loadPlatDef(bus);
    if (platDef.empty())
    {
        return false;
    }

    auto map = chif::buildSegmentBusMap(chif::parseI2cSegments(platDef));
    bool complete = !map.empty();
    smif.setSegmentBusMap(std::move(map));
    smif.setPlatDef(std::move(platDef));
    return complete;
}

int onTerminate(sd_event_source* source, const struct signalfd_siginfo* /*si*/,
                void* /*userdata*/)
{
    sd_event_exit(sd_event_source_get_event(source), 0);
    return 0;
}

// Real device channel wrapping /dev/chif24
class DeviceChannel : public chif::Channel
{
  public:
    explicit DeviceChannel(int fd) : fd_(fd) {}

    ~DeviceChannel() override
    {
        if (fd_ >= 0)
        {
            close(fd_);
        }
    }

    DeviceChannel(const DeviceChannel&) = delete;
    DeviceChannel& operator=(const DeviceChannel&) = delete;

    ssize_t read(std::span<uint8_t> buf) override
    {
        return ::read(fd_, buf.data(), buf.size());
    }

    ssize_t write(std::span<const uint8_t> buf) override
    {
        return ::write(fd_, buf.data(), buf.size());
    }

    int pollFd() const override
    {
        return fd_;
    }

  private:
    int fd_;
};

} // namespace

int main()
{
    lg2::info("GXP CHIF service starting, version 1.0.0");

    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg): POSIX API
    int fd = open(chifDevice, O_RDWR | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0)
    {
        lg2::error("Failed to open {DEV}: {ERR}", "DEV", chifDevice, "ERR",
                   strerror(errno));
        return 1;
    }

    auto channel = std::make_unique<DeviceChannel>(fd);

    sd_event* event = nullptr;
    if (int r = sd_event_default(&event); r < 0)
    {
        lg2::error("Failed to create event loop: {ERR}", "ERR", strerror(-r));
        return 1;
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
    chif::EvStorage evStorage("/var/lib/chif/evs.dat", evSram);
    if (evStorage.load() < 0)
    {
        lg2::warning("EV storage failed to load, starting with empty store");
    }

    EvStoreObject evStoreObject(bus, evStorage);

    // Boot configuration bridges between D-Bus and the EV store.
    chif::BootService bootService(bus, evStorage);
    chif::BiosConfigService biosConfigService(bus, evStorage);

    // Build daemon and register handlers
    chif::ChifDaemon daemon(std::move(channel));
    daemon.registerHandler(
        std::make_unique<chif::RomService>(smbiosWriter, &mdrBridge));
    auto smifService = std::make_unique<chif::SmifService>(&bus, &evStorage);
    auto* smif = smifService.get();
    bool platDefLoaded = installPlatDef(bus, *smif);
    daemon.registerHandler(std::move(smifService));
    daemon.registerHandler(std::make_unique<chif::HealthService>());

    sdbusplus::bus::match_t inventoryMatch(
        bus,
        sdbusplus::bus::match::rules::interfacesAdded() +
            sdbusplus::bus::match::rules::argNpath(0, inventoryPathPrefix),
        [&bus, smif, &platDefLoaded](sdbusplus::message_t&) {
            if (!platDefLoaded)
            {
                platDefLoaded = installPlatDef(bus, *smif);
            }
        });

    sigset_t ss;
    sigemptyset(&ss);
    sigaddset(&ss, SIGTERM);
    sigaddset(&ss, SIGINT);
    sigprocmask(SIG_BLOCK, &ss, nullptr);
    sd_event_add_signal(event, nullptr, SIGTERM, onTerminate, nullptr);
    sd_event_add_signal(event, nullptr, SIGINT, onTerminate, nullptr);

    // Run the main event loop (blocks until stopped)
    daemon.run(event);

    bus.detach_event();
    sd_event_unref(event);
    lg2::info("GXP CHIF service exiting");
    return 0;
}
