# CHIF service

The host BIOS of HPE servers talks to the BMC through CHIF ("Channel Interface"),
a proprietary protocol only found on HPE systems.

The service receives the SMBIOS, BIOS EVs (Environment variables), and network
configuration, but also handles I2C and PlatDef requests from the host.

## Layout

The service runs on an `sdbusplus::async::context`. The CHIF handlers are
synchronous and never call D-Bus. They answer from memory, which holds the EV
store, the network cache and the PlatDef, and write the reply into a fixed
4 KiB buffer.

The service owns the D-Bus name `xyz.openbmc_project.Chif`. The object
`/xyz/openbmc_project/chif/ev_store` implements
`xyz.openbmc_project.Common.FactoryReset`, which empties the EV store (for
platform-init CMOS reset).

The events the host BIOS reports with the SMIF commands 0x0146 (quick add) and
0x0148 (quick modify) are kept in phosphor-logging only. Each event becomes an
entry created through `xyz.openbmc_project.Logging.Create`, and the ID of the
entry is the event number reported to the host. An event marked as repaired
gets `Resolved` set. The message and resolution come from the event table in
`host_event_registry.cpp`. These replies wait for phosphor-logging: the handler
returns `chif::Error::deferred` and sends the reply through the daemon later.

## Conventions

- Protocol, file and store code returns `std::expected` or `std::optional`.
  Exceptions come only from sdbusplus and are caught in the D-Bus code. A
  handler that cannot reply returns a `chif::Error`, which the daemon logs
  and counts.
- Packets are never cast to structs. `wire::ByteReader` decodes them and
  `wire::ByteWriter` encodes them. Both stop at the end of the buffer and
  keep an error flag to check once.
- Everything from the host and the host flash is untrusted. Sizes taken from
  it are checked against the buffer and capped.

## Debugging

The service logs to the journal under `xyz.openbmc_project.Chif.service`.

| What                | How                                                       |
| ------------------- | --------------------------------------------------------- |
| Packet trace on/off | `systemctl kill -s USR1 xyz.openbmc_project.Chif.service` |
| Packet counters     | `systemctl kill -s USR2 xyz.openbmc_project.Chif.service` |
| Debug messages      | see below                                                 |

The packet trace logs every request and reply at info level with a hexdump
of up to 128 bytes. A dropped request and the first request of an
unimplemented SMIF command are logged as warnings.

Debug messages are dropped twice by default. To see them until the next BMC
reboot:

```sh
mkdir -p /run/systemd/system/xyz.openbmc_project.Chif.service.d \
         /run/systemd/journald.conf.d
printf '[Service]\nEnvironment=DEBUG_INVOCATION=1\n' \
    > /run/systemd/system/xyz.openbmc_project.Chif.service.d/debug.conf
printf '[Journal]\nMaxLevelStore=debug\n' \
    > /run/systemd/journald.conf.d/zz-debug.conf
systemctl daemon-reload
systemctl restart systemd-journald xyz.openbmc_project.Chif.service
journalctl -u xyz.openbmc_project.Chif.service -p debug
```

The journald override stores debug messages of every service, so remove both
files and restart again when done.
