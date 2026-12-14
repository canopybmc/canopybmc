// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#pragma once

#include <sdbusplus/async.hpp>

#include <chrono>
#include <functional>
#include <optional>
#include <string>
#include <utility>

namespace chif::dbus
{

/** @brief Looks up the service that implements an interface at a path.
 *
 *  The lookup goes through the object mapper.
 *
 *  @param[in] ctx - The async context.
 *  @param[in] path - The object path.
 *  @param[in] interface - The interface name.
 *
 *  @return The service name, or std::nullopt if there is none or the lookup
 *          fails.
 */
sdbusplus::async::task<std::optional<std::string>> findService(
    sdbusplus::async::context& ctx, std::string path, std::string interface);

/** @brief Runs a task some time after a trigger.
 *
 *  A burst of triggers, for example the PropertiesChanged signals of one
 *  D-Bus update, results in a single run. A trigger while the task runs
 *  schedules another run afterwards.
 *
 *  The owner of the Debouncer must outlive the run loop of the context.
 */
class Debouncer
{
  public:
    using Work = std::function<sdbusplus::async::task<>()>;

    /** @brief Constructs the debouncer.
     *
     *  @param[in] ctx - The async context that runs the work.
     *  @param[in] delay - The time between the first trigger and the run.
     *  @param[in] work - The task to run.
     */
    Debouncer(sdbusplus::async::context& ctx, std::chrono::milliseconds delay,
              Work work) : ctx(ctx), delay(delay), work(std::move(work))
    {}

    /** @brief Schedules a run unless one is pending already. */
    void trigger();

  private:
    sdbusplus::async::task<> run();

    sdbusplus::async::context& ctx;
    std::chrono::milliseconds delay;
    Work work;
    bool pending = false;
};

} // namespace chif::dbus
