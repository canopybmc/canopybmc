// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#include "mdr_bridge.hpp"

#include <phosphor-logging/lg2.hpp>
#include <sdbusplus/async.hpp>
#include <xyz/openbmc_project/Smbios/MDR_V2/client.hpp>

#include <exception>

namespace chif
{

namespace
{
using MDRV2 = sdbusplus::client::xyz::openbmc_project::smbios::MDRV2<>;

constexpr auto mdrService = "xyz.openbmc_project.Smbios.MDR_V2";
constexpr auto mdrPath = "/xyz/openbmc_project/Smbios/MDR_V2";
} // namespace

void MdrBridge::smbiosUpdated()
{
    ctx.spawn(synchronize());
}

sdbusplus::async::task<> MdrBridge::synchronize()
{
    try
    {
        co_await MDRV2(ctx)
            .service(mdrService)
            .path(mdrPath)
            .agent_synchronize_data();
        lg2::info("MDR AgentSynchronizeData called successfully");
    }
    catch (const std::exception& e)
    {
        lg2::error("MDR AgentSynchronizeData failed: {ERR}", "ERR", e.what());
    }
}

} // namespace chif
