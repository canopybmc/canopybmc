// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#pragma once

#include <sdbusplus/async.hpp>

namespace chif
{

/** @brief Receives a notification when a new SMBIOS file has been written. */
class SmbiosConsumer
{
  public:
    SmbiosConsumer() = default;
    SmbiosConsumer(const SmbiosConsumer&) = delete;
    SmbiosConsumer& operator=(const SmbiosConsumer&) = delete;
    SmbiosConsumer(SmbiosConsumer&&) = delete;
    SmbiosConsumer& operator=(SmbiosConsumer&&) = delete;
    virtual ~SmbiosConsumer() = default;

    /** @brief Called after the SMBIOS file has been written. */
    virtual void smbiosUpdated() = 0;
};

/** @brief Calls AgentSynchronizeData() on smbios-mdr.
 *
 *  smbios-mdr then parses the new SMBIOS file into the inventory. The call
 *  runs in the background, so the CHIF reply to the host does not wait for
 *  it.
 */
class MdrBridge final : public SmbiosConsumer
{
  public:
    explicit MdrBridge(sdbusplus::async::context& ctx) : ctx(ctx) {}

    void smbiosUpdated() override;

  private:
    sdbusplus::async::task<> synchronize();

    sdbusplus::async::context& ctx;
};

} // namespace chif
