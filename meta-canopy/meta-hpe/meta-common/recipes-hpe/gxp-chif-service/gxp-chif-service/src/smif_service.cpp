// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#include "smif_service.hpp"

#include "ev_storage.hpp"
#include "packet.hpp"
#include "platdef_query.hpp"

#include <fcntl.h>
#include <linux/i2c-dev.h>
#include <linux/i2c.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <phosphor-logging/lg2.hpp>
#include <sdbusplus/bus.hpp>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <format>
#include <fstream>
#include <ios>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace chif
{

// ---------------------------------------------------------------------------
// Platform identity helpers
// ---------------------------------------------------------------------------

std::string SmifService::readDtString(const char* path)
{
    std::ifstream f(path, std::ios::binary);
    if (!f)
    {
        return {};
    }
    std::string s;
    std::getline(f, s, '\0');
    while (!s.empty() &&
           (s.back() == '\0' || s.back() == ' ' || s.back() == '\n'))
    {
        s.pop_back();
    }
    return s;
}

std::string SmifService::deriveShortProductId(const std::string& model)
{
    std::string s = model;

    constexpr std::string_view prefix = "HPE ProLiant ";
    if (s.starts_with(prefix))
    {
        s.erase(0, prefix.size());
    }

    // " Gen11" becomes "G11", " Gen12" becomes "G12".
    auto genPos = s.find(" Gen");
    if (genPos != std::string::npos)
    {
        s.replace(genPos, 4, "G");
    }

    std::erase(s, ' ');
    return s;
}

SmifService::SmifService(sdbusplus::bus_t* bus, EvStorage* evStorage,
                         std::unordered_map<uint8_t, int> segmentBusMap,
                         std::string netInterface) :
    bus_(bus), evStorage_(evStorage), segmentToBus_(std::move(segmentBusMap)),
    netInterface_(std::move(netInterface))
{
    boardSerial_ = readDtString("/proc/device-tree/serial-number");
    if (boardSerial_.empty())
    {
        boardSerial_ = "UNKNOWN";
        lg2::warning("No serial number in device-tree, using fallback");
    }

    productId_ = deriveShortProductId(readDtString("/proc/device-tree/model"));
    if (productId_.empty())
    {
        productId_ = "UNKNOWN";
        lg2::warning("No model in device-tree, using fallback");
    }

    lg2::info("Platform serial: {SN}, product ID: {PID}", "SN", boardSerial_,
              "PID", productId_);
}

void SmifService::setPlatDef(std::vector<uint8_t> platDef)
{
    platDef_ = std::move(platDef);
}

void SmifService::setSegmentBusMap(
    std::unordered_map<uint8_t, int> segmentBusMap)
{
    segmentToBus_ = std::move(segmentBusMap);
    lg2::info("I2C proxy: {CNT} segment mappings installed", "CNT",
              segmentToBus_.size());
}

// ---------------------------------------------------------------------------
// Response helpers
// ---------------------------------------------------------------------------

int SmifService::buildSimpleResponse(
    const ChifPktHeader& hdr, std::span<uint8_t> response, uint32_t errorCode)
{
    return emitResponse(hdr, response, errorCode);
}

int SmifService::buildEvDataResponse(
    const ChifPktHeader& hdr, std::span<uint8_t> response, const EvEntry& ev)
{
    // Layout: [header 8][errorCode 4][name 32][dataLen 2][data N]

    // The ROM expects a fixed 4-byte descriptor for CQHMEM.
    static constexpr std::array<uint8_t, 4> cqhmemData = {
        0x40, 0x60, 0x54, 0x00};
    std::span<const uint8_t> data = ev.data;
    if (ev.name.starts_with("CQHMEM"))
    {
        data = cqhmemData;
    }

    size_t payloadSize =
        sizeof(uint32_t) + maxEvNameLen + sizeof(uint16_t) + data.size();
    auto respSize = static_cast<uint16_t>(sizeof(ChifPktHeader) + payloadSize);

    if (response.size() < respSize)
    {
        return buildSimpleResponse(hdr, response, 3);
    }

    std::fill_n(response.data(), respSize, uint8_t{0});
    initResponse(response, hdr, respSize);

    auto resp = responsePayload(response);

    size_t nameLen = std::min(ev.name.size(), maxEvNameLen - 1);
    std::memcpy(resp.data() + sizeof(uint32_t), ev.name.c_str(), nameLen);

    auto dataLen = static_cast<uint16_t>(data.size());
    std::memcpy(resp.data() + sizeof(uint32_t) + maxEvNameLen, &dataLen,
                sizeof(dataLen));

    if (!data.empty())
    {
        std::memcpy(resp.data() + sizeof(uint32_t) + maxEvNameLen +
                        sizeof(uint16_t),
                    data.data(), data.size());
    }

    return respSize;
}

// ---------------------------------------------------------------------------
// EV command handlers
// ---------------------------------------------------------------------------

constexpr uint32_t ev(EvError e)
{
    return static_cast<uint32_t>(e);
}

// Read a NUL-terminated EV name from its fixed-size field in a request.
static std::string evName(std::span<const uint8_t> field)
{
    field = field.first(maxEvNameLen - 1);
    return {field.begin(), std::ranges::find(field, 0)};
}

int SmifService::handleGetEvByIndex(const ChifPktHeader& hdr,
                                    std::span<const uint8_t> reqPayload,
                                    std::span<uint8_t> response)
{
    if (evStorage_ == nullptr || reqPayload.size() < sizeof(uint32_t))
    {
        return buildSimpleResponse(hdr, response, ev(EvError::deviceError));
    }

    uint32_t index = 0;
    std::memcpy(&index, reqPayload.data(), sizeof(index));

    auto entry = evStorage_->getByIndex(index);
    if (!entry)
    {
        lg2::debug("smif EV: get index {IDX} -> no such EV", "IDX", index);
        return buildSimpleResponse(hdr, response, ev(EvError::noSuchEv));
    }
    lg2::debug("smif EV: get index {IDX} -> {NAME} ({BYTES} bytes)", "IDX",
               index, "NAME", entry->name, "BYTES", entry->data.size());
    return buildEvDataResponse(hdr, response, *entry);
}

int SmifService::handleSetDeleteEv(const ChifPktHeader& hdr,
                                   std::span<const uint8_t> reqPayload,
                                   std::span<uint8_t> response)
{
    if (evStorage_ == nullptr || reqPayload.size() < sizeof(uint32_t))
    {
        return buildSimpleResponse(hdr, response, ev(EvError::noSuchEv));
    }

    uint8_t flags = reqPayload[0];
    lg2::debug("smif EV: set/delete flags={FLAGS}", "FLAGS", flags);

    if ((flags & evFlagDeleteAll) != 0)
    {
        bool ok = evStorage_->deleteAll();
        lg2::debug("smif EV: delete-all -> {OK}", "OK", ok);
        return buildSimpleResponse(
            hdr, response,
            ok ? ev(EvError::success) : ev(EvError::nameTooLong));
    }

    if ((flags & evFlagDelete) != 0)
    {
        if (reqPayload.size() < sizeof(uint32_t) + maxEvNameLen)
        {
            return buildSimpleResponse(hdr, response, ev(EvError::noSuchEv));
        }
        auto nameField = reqPayload.subspan(sizeof(uint32_t), maxEvNameLen);
        if (nameField.back() != 0x00)
        {
            return buildSimpleResponse(hdr, response, ev(EvError::nameTooLong));
        }
        std::string name = evName(nameField);
        bool ok = evStorage_->del(name);
        lg2::debug("smif EV: delete {NAME} -> {OK}", "NAME", name, "OK", ok);
        return buildSimpleResponse(
            hdr, response,
            ok ? ev(EvError::success) : ev(EvError::deviceError));
    }

    if ((flags & evFlagSet) != 0)
    {
        constexpr size_t minSetPayload =
            sizeof(uint32_t) + maxEvNameLen + sizeof(uint16_t);
        if (reqPayload.size() < minSetPayload)
        {
            return buildSimpleResponse(hdr, response, ev(EvError::noSuchEv));
        }

        std::string name = evName(reqPayload.subspan(sizeof(uint32_t)));

        uint16_t dataLen = 0;
        std::memcpy(&dataLen,
                    reqPayload.data() + sizeof(uint32_t) + maxEvNameLen,
                    sizeof(dataLen));

        if (dataLen > maxEvDataSize)
        {
            return buildSimpleResponse(hdr, response,
                                       ev(EvError::dataTooLarge));
        }

        // Set with sz_ev=0 is treated as delete
        if (dataLen == 0)
        {
            lg2::debug("smif EV: set {NAME} size 0 -> delete", "NAME", name);
            evStorage_->del(name);
            return buildSimpleResponse(hdr, response, ev(EvError::success));
        }

        if (reqPayload.size() < minSetPayload + dataLen)
        {
            return buildSimpleResponse(hdr, response, ev(EvError::noSuchEv));
        }

        auto data = reqPayload.subspan(minSetPayload, dataLen);
        bool ok = evStorage_->set(name, data);
        lg2::debug("smif EV: set {NAME} ({BYTES} bytes) -> {OK}", "NAME", name,
                   "BYTES", dataLen, "OK", ok);
        return buildSimpleResponse(
            hdr, response,
            ok ? ev(EvError::success) : ev(EvError::nameTooLong));
    }

    return buildSimpleResponse(hdr, response, ev(EvError::unsupported));
}

int SmifService::handleGetEvByName(const ChifPktHeader& hdr,
                                   std::span<const uint8_t> reqPayload,
                                   std::span<uint8_t> response)
{
    if (reqPayload.size() < maxEvNameLen)
    {
        return buildSimpleResponse(hdr, response, ev(EvError::noSuchEv));
    }
    if (evStorage_ == nullptr)
    {
        return buildSimpleResponse(hdr, response, ev(EvError::deviceError));
    }
    if (reqPayload[maxEvNameLen - 1] != 0x00)
    {
        return buildSimpleResponse(hdr, response, ev(EvError::nameTooLong));
    }

    std::string name = evName(reqPayload);

    auto entry = evStorage_->getByName(name);
    if (!entry)
    {
        lg2::debug("smif EV: get name {NAME} -> no such EV", "NAME", name);
        return buildSimpleResponse(hdr, response, ev(EvError::noSuchEv));
    }
    lg2::debug("smif EV: get name {NAME} -> {BYTES} bytes", "NAME", name,
               "BYTES", entry->data.size());
    return buildEvDataResponse(hdr, response, *entry);
}

int SmifService::handleEvStats(const ChifPktHeader& hdr,
                               std::span<uint8_t> response)
{
    struct EvStats
    {
        uint32_t errorCode;
        uint32_t remSize;    // remaining space in the EV file in bytes
        uint32_t presentEvs; // number of EVs stored
        uint32_t maxSizeKb;  // max EV file size in KiB
    } __attribute__((packed));

    uint32_t remSize = evStorage_ != nullptr
                           ? static_cast<uint32_t>(evStorage_->remainingSize())
                           : 0;
    uint32_t presentEvs = evStorage_ != nullptr ? evStorage_->count() : 0;
    auto maxSizeKb = static_cast<uint32_t>(EvStorage::maxSize() / 1024);

    lg2::debug("smif EV: stats present={CNT} rem={REM}B max={MAX}KiB", "CNT",
               presentEvs, "REM", remSize, "MAX", maxSizeKb);

    EvStats stats{};
    stats.remSize = remSize;
    stats.presentEvs = presentEvs;
    stats.maxSizeKb = maxSizeKb;
    return emitResponse(hdr, response, stats);
}

int SmifService::handleEvState(const ChifPktHeader& hdr,
                               std::span<uint8_t> response)
{
    // HPE layout: [errorCode u32][vsp_connection_status u32]
    constexpr size_t payloadSize = 2 * sizeof(uint32_t); // 8 bytes
    constexpr auto respSize =
        static_cast<uint16_t>(sizeof(ChifPktHeader) + payloadSize);

    if (response.size() < respSize)
    {
        return -1;
    }

    std::fill_n(response.data(), respSize, uint8_t{0});
    initResponse(response, hdr, respSize);

    auto resp = responsePayload(response);
    // errorCode = 0 (already zeroed)
    uint32_t connected = 1; // VSP connected
    std::memcpy(resp.data() + 4, &connected, sizeof(connected));

    return respSize;
}

int SmifService::handleGetEvAuthStatus(const ChifPktHeader& hdr,
                                       std::span<uint8_t> response)
{
    // Return "all authenticated", matching HPE's OpenBMC behavior.
    // HPE returns hardcoded values without performing real verification.
    // pkt_812d is 124 bytes of payload.
    constexpr size_t authPayloadSize = 124;
    constexpr auto respSize =
        static_cast<uint16_t>(sizeof(ChifPktHeader) + authPayloadSize);

    if (response.size() < respSize)
    {
        return -1;
    }

    std::fill_n(response.data(), respSize, uint8_t{0});
    initResponse(response, hdr, respSize);

    auto resp = responsePayload(response);
    // ErrorCode = 0 (already zeroed)
    uint32_t version = 1;
    std::memcpy(resp.data() + 4, &version, sizeof(version)); // AuthVersion
    resp[8] = 0x01;  // ImageAuthBitField: single side A active
    resp[9] = 0x01;  // SideA: authenticated
    resp[10] = 0x01; // SideB: authenticated
    // RemediationAction at [11] = 0 (none)
    // ValidatingAgent at [58..59] = 0 (BMC)
    // All other fields (signatures, GUIDs) left zeroed

    return respSize;
}

// ---------------------------------------------------------------------------
// I2C proxy handler (0x0072)
// ---------------------------------------------------------------------------

// pkt_0072 payload offsets
static constexpr size_t i2cOffAddress = 12;
static constexpr size_t i2cOffSegment = 14;
static constexpr size_t i2cOffWriteLen = 15;
static constexpr size_t i2cOffReadLen = 16;
static constexpr size_t i2cOffData = 17;
static constexpr size_t i2cMinPayload = 17;

// pkt_8072 response layout (matches HPE's packed struct)
struct I2cResponse
{
    uint32_t errcode;
    std::array<uint8_t, 8> reserved1;
    uint16_t address;
    uint8_t engine;
    uint8_t reserved2;
    uint8_t readLen;
    std::array<uint8_t, 32> data;
} __attribute__((packed));

static_assert(sizeof(I2cResponse) == 49, "I2cResponse must be 49 bytes");

static constexpr auto i2cRespSize =
    static_cast<uint16_t>(sizeof(ChifPktHeader) + sizeof(I2cResponse));
static constexpr size_t i2cRespOffError = offsetof(I2cResponse, errcode);
static constexpr size_t i2cRespOffAddress = offsetof(I2cResponse, address);
static constexpr size_t i2cRespOffSegment = offsetof(I2cResponse, engine);
static constexpr size_t i2cRespOffReadLen = offsetof(I2cResponse, readLen);
static constexpr size_t i2cRespOffData = offsetof(I2cResponse, data);

// I2C error codes (100-series, from HPE i2c_return_codes.hpp)
static constexpr uint32_t i2cGeneralError = 101;
static constexpr uint32_t i2cBusTimeout = 105;
static constexpr uint32_t i2cSegmentNotFound = 108;
static constexpr uint32_t i2cAddressNack = 116;

static uint32_t i2cErrorFromErrno(int err)
{
    switch (err)
    {
        case ENXIO:
            return i2cAddressNack;
        case ETIMEDOUT:
            return i2cBusTimeout;
        default:
            return i2cGeneralError;
    }
}

int SmifService::handleI2cProxy(const ChifPktHeader& hdr,
                                std::span<const uint8_t> reqPayload,
                                std::span<uint8_t> response)
{
    if (response.size() < i2cRespSize)
    {
        return -1;
    }

    std::fill_n(response.data(), i2cRespSize, uint8_t{0});
    initResponse(response, hdr, i2cRespSize);
    auto resp = responsePayload(response);

    if (reqPayload.size() < i2cMinPayload)
    {
        uint32_t err = i2cGeneralError;
        std::memcpy(resp.data() + i2cRespOffError, &err, sizeof(err));
        return i2cRespSize;
    }

    uint16_t address = 0;
    std::memcpy(&address, reqPayload.data() + i2cOffAddress, sizeof(address));
    uint8_t segment = reqPayload[i2cOffSegment];
    uint8_t writeLen = reqPayload[i2cOffWriteLen];
    uint8_t readLen = reqPayload[i2cOffReadLen];

    // Echo address and segment in response
    std::memcpy(resp.data() + i2cRespOffAddress, &address, sizeof(address));
    resp[i2cRespOffSegment] = segment;

    if (writeLen == 0 && readLen == 0)
    {
        return i2cRespSize;
    }

    if (writeLen > 32 || readLen > 32)
    {
        uint32_t err = i2cGeneralError;
        std::memcpy(resp.data() + i2cRespOffError, &err, sizeof(err));
        return i2cRespSize;
    }

    auto it = segmentToBus_.find(segment);
    if (it == segmentToBus_.end())
    {
        uint32_t err = i2cSegmentNotFound;
        std::memcpy(resp.data() + i2cRespOffError, &err, sizeof(err));
        return i2cRespSize;
    }

    int busNum = it->second;
    uint8_t i2cAddr = static_cast<uint8_t>(address >> 1);

    auto devPath = std::format("/dev/i2c-{}", busNum);

    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg): POSIX API
    int fd = open(devPath.c_str(), O_RDWR);
    if (fd < 0)
    {
        lg2::warning("I2C proxy: failed to open {DEV}: {ERR}", "DEV", devPath,
                     "ERR", strerror(errno));
        uint32_t err = i2cGeneralError;
        std::memcpy(resp.data() + i2cRespOffError, &err, sizeof(err));
        return i2cRespSize;
    }

    std::array<i2c_msg, 2> msgs{};
    size_t numMsgs = 0;
    std::array<uint8_t, 32> writeBuf{};
    std::array<uint8_t, 32> readBuf{};

    if (writeLen > 0)
    {
        size_t available = reqPayload.size() - i2cOffData;
        if (static_cast<size_t>(writeLen) > available)
        {
            uint32_t err = i2cGeneralError;
            std::memcpy(resp.data() + i2cRespOffError, &err, sizeof(err));
            close(fd);
            return i2cRespSize;
        }
        std::memcpy(writeBuf.data(), reqPayload.data() + i2cOffData, writeLen);

        msgs[numMsgs].addr = i2cAddr;
        msgs[numMsgs].flags = 0;
        msgs[numMsgs].len = writeLen;
        msgs[numMsgs].buf = writeBuf.data();
        numMsgs++;
    }

    if (readLen > 0)
    {
        msgs[numMsgs].addr = i2cAddr;
        msgs[numMsgs].flags = I2C_M_RD;
        msgs[numMsgs].len = readLen;
        msgs[numMsgs].buf = readBuf.data();
        numMsgs++;
    }

    struct i2c_rdwr_ioctl_data transfer{};
    transfer.msgs = msgs.data();
    transfer.nmsgs = static_cast<uint32_t>(numMsgs);

    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg): POSIX API
    int rc = ioctl(fd, I2C_RDWR, &transfer);
    close(fd);

    if (rc < 0)
    {
        int savedErrno = errno;
        lg2::warning("I2C proxy: ioctl failed seg={SEG} addr={ADDR} "
                     "bus={BUS}: {ERR}",
                     "SEG", lg2::hex, segment, "ADDR", lg2::hex, i2cAddr, "BUS",
                     busNum, "ERR", strerror(savedErrno));
        uint32_t err = i2cErrorFromErrno(savedErrno);
        std::memcpy(resp.data() + i2cRespOffError, &err, sizeof(err));
        return i2cRespSize;
    }

    resp[i2cRespOffReadLen] = readLen;
    if (readLen > 0)
    {
        std::memcpy(resp.data() + i2cRespOffData, readBuf.data(), readLen);
    }

    return i2cRespSize;
}

// ---------------------------------------------------------------------------
// PlatDef v1 download handler (0x0200)
// ---------------------------------------------------------------------------

int SmifService::handlePlatDefDownload(const ChifPktHeader& hdr,
                                       std::span<const uint8_t> reqPayload,
                                       std::span<uint8_t> response)
{
    constexpr auto respSize =
        static_cast<uint16_t>(sizeof(ChifPktHeader) + sizeof(PlatDefPacket));
    if (response.size() < respSize)
    {
        return buildSimpleResponse(hdr, response, 1);
    }

    auto req = std::make_unique<PlatDefPacket>();
    std::memcpy(req.get(), reqPayload.data(),
                std::min(reqPayload.size(), sizeof(PlatDefPacket)));

    auto rsp = std::make_unique<PlatDefPacket>();
    queryPlatDef(platDef_, *req, *rsp);
    auto rc = static_cast<PlatDefRc>(rsp->errorCode);
    if (rc == PlatDefRc::busy || rc == PlatDefRc::badRequest)
    {
        lg2::warning("PlatDef: op {OP} failed with {RC}", "OP", req->op, "RC",
                     rsp->errorCode);
    }

    return emitResponse(hdr, response, *rsp);
}

// ---------------------------------------------------------------------------
// Security state handlers (0x0139 get, 0x0158 set)
// ---------------------------------------------------------------------------

int SmifService::handleSecurityStateGet(const ChifPktHeader& hdr,
                                        std::span<uint8_t> response)
{
    // pkt_8139: rcode(4) + security_state(1) + reserved(3) = 8 bytes payload
    constexpr size_t payloadSize = 8;
    constexpr auto respSize =
        static_cast<uint16_t>(sizeof(ChifPktHeader) + payloadSize);

    if (response.size() < respSize)
    {
        return -1;
    }

    std::fill_n(response.data(), respSize, uint8_t{0});
    initResponse(response, hdr, respSize);

    auto resp = responsePayload(response);
    // ErrorCode = 0 (already zeroed)
    resp[sizeof(uint32_t)] = static_cast<uint8_t>(SecurityState::production);

    return respSize;
}

int SmifService::handleSecurityStateSet(const ChifPktHeader& hdr,
                                        std::span<const uint8_t> reqPayload,
                                        std::span<uint8_t> response)
{
    // The BIOS sends its security state value. Accept and log it.
    uint32_t secState = 0;
    if (reqPayload.size() >= sizeof(secState))
    {
        std::memcpy(&secState, reqPayload.data(), sizeof(secState));
    }
    lg2::info("SMIF 0x0158: BIOS set security state = {STATE}", "STATE",
              secState);

    return buildSimpleResponse(hdr, response, 0);
}

// ---------------------------------------------------------------------------
// Field access handler (0x0153)
// ---------------------------------------------------------------------------

// Payload layout (shared by request and response):
//   [rcode u32][op u32][sz u32][reserved u32][buf 256] = 272 bytes
static constexpr size_t fieldBufSize = 256;
static constexpr size_t fieldPayloadSize = 4 * sizeof(uint32_t) + fieldBufSize;
static constexpr auto fieldRespSize =
    static_cast<uint16_t>(sizeof(ChifPktHeader) + fieldPayloadSize);

constexpr uint32_t fop(FieldOp o)
{
    return static_cast<uint32_t>(o);
}

int SmifService::handleFieldAccess(const ChifPktHeader& hdr,
                                   std::span<const uint8_t> reqPayload,
                                   std::span<uint8_t> response)
{
    if (response.size() < fieldRespSize)
    {
        return -1;
    }

    std::fill_n(response.data(), fieldRespSize, uint8_t{0});
    initResponse(response, hdr, fieldRespSize);
    auto resp = responsePayload(response);

    // op is at offset 4 (offset 0 is rcode, always 0 on send)
    uint32_t op = 0;
    if (reqPayload.size() >= 2 * sizeof(uint32_t))
    {
        std::memcpy(&op, reqPayload.data() + 4, sizeof(op));
    }

    uint32_t rcode = 0;
    uint32_t sz = 0;

    switch (op)
    {
        case fop(FieldOp::readSN):
        {
            sz = static_cast<uint32_t>(
                std::min(boardSerial_.size(), fieldBufSize));
            std::memcpy(resp.data() + 16, boardSerial_.data(), sz);
            lg2::info("SMIF 0x0153: read S/N = '{SN}'", "SN", boardSerial_);
            break;
        }
        case fop(FieldOp::readProdId):
        {
            sz = static_cast<uint32_t>(
                std::min(productId_.size(), fieldBufSize));
            std::memcpy(resp.data() + 16, productId_.data(), sz);
            lg2::info("SMIF 0x0153: read ProdID = '{PID}'", "PID", productId_);
            break;
        }
        default:
            break;
    }

    std::memcpy(resp.data(), &rcode, sizeof(rcode));
    std::memcpy(resp.data() + 4, &op, sizeof(op));
    std::memcpy(resp.data() + 8, &sz, sizeof(sz));

    return fieldRespSize;
}

// ---------------------------------------------------------------------------
// SmifService::handle: main dispatch
// ---------------------------------------------------------------------------
int SmifService::handle(std::span<const uint8_t> request,
                        std::span<uint8_t> response)
{
    if (request.size() < sizeof(ChifPktHeader))
    {
        return -1;
    }

    constexpr auto respSize =
        static_cast<uint16_t>(sizeof(ChifPktHeader) + sizeof(uint32_t));

    if (response.size() < respSize)
    {
        return -1;
    }

    auto hdr = parseHeader(request);
    auto reqPayload = payload(request);

    switch (hdr.command)
    {
        // ---- EV storage (real implementation) ----
        case smifCmdGetEvByIndex:
            return handleGetEvByIndex(hdr, reqPayload, response);
        case smifCmdSetDeleteEv:
            return handleSetDeleteEv(hdr, reqPayload, response);
        case smifCmdGetEvByName:
            return handleGetEvByName(hdr, reqPayload, response);
        case smifCmdEvStats:
            return handleEvStats(hdr, response);
        case smifCmdEvState:
            return handleEvState(hdr, response);

        // ---- BIOS image auth status (Secure Start) ----
        case smifCmdGetEvAuthStatus:
            return handleGetEvAuthStatus(hdr, response);

        // ---- Security state ----
        case smifCmdSecurityStateGet:
            return handleSecurityStateGet(hdr, response);
        case smifCmdSecurityStateSet:
            return handleSecurityStateSet(hdr, reqPayload, response);

        // ---- I2C proxy ----
        case smifCmdI2cTransaction:
            return handleI2cProxy(hdr, reqPayload, response);

        // ---- PlatDef v1 download ----
        case smifCmdPlatDefUpload:
            return handlePlatDefDownload(hdr, reqPayload, response);

        // ---- Field access (serial number, product ID) ----
        case smifCmdFieldAccess:
            return handleFieldAccess(hdr, reqPayload, response);

        // ---- Network configuration ----
        case smifCmdIPv4Config:
            return handleIPv4Config(hdr, response);
        case smifCmdNicConfig:
            return handleNicConfig(hdr, response);
        case smifCmdIPv6Config:
            return handleIPv6Config(hdr, response);

        default:
            return buildSimpleResponse(hdr, response, 0);
    }
}

} // namespace chif
