// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#include "dbus.hpp"

#include <phosphor-logging/lg2.hpp>
#include <xyz/openbmc_project/ObjectMapper/client.hpp>

#include <exception>
#include <optional>
#include <string>

namespace chif::dbus
{

using ObjectMapper = sdbusplus::client::xyz::openbmc_project::ObjectMapper<>;

sdbusplus::async::task<std::optional<std::string>> findService(
    sdbusplus::async::context& ctx, std::string path, std::string interface)
{
    try
    {
        auto mapper = ObjectMapper(ctx)
                          .service(ObjectMapper::default_service)
                          .path(ObjectMapper::instance_path);
        auto services = co_await mapper.get_object(path, {interface});
        if (!services.empty())
        {
            co_return services.begin()->first;
        }
    }
    catch (const std::exception& e)
    {
        lg2::debug("Mapper: no service for {IFACE} at {PATH}: {ERR}", "IFACE",
                   interface, "PATH", path, "ERR", e.what());
    }
    co_return std::nullopt;
}

void Debouncer::trigger()
{
    if (pending)
    {
        return;
    }
    pending = true;
    ctx.spawn(run());
}

sdbusplus::async::task<> Debouncer::run()
{
    co_await sdbusplus::async::sleep_for(ctx, delay);
    // Clear before running, so a trigger during the work runs it again.
    pending = false;
    co_await work();
}

} // namespace chif::dbus
