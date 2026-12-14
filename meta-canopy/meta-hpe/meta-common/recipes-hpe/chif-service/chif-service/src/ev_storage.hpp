// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#pragma once

#include <sys/types.h>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace chif
{

class UniqueFd;

/** @name Store limits
 *  @{
 */
inline constexpr size_t maxEvFileSize = 65536;
inline constexpr size_t maxEvNameLen = 32;
inline constexpr size_t maxEvDataSize = 3966;
inline constexpr uint32_t evFileMagic = 0x31535645; ///< "EVS1" LE
/** @} */

inline constexpr uint32_t evSramTag = 0x54535645; ///< "EVST" LE
inline constexpr size_t evSramSlotSize = 0x11000;

/** @brief Result codes of the EV commands, as sent to the host.
 *
 *  Keep the enumerators in order.
 */
enum class EvError : uint32_t
{
    success = 0,
    deviceError,
    noSuchEv,
    nameTooLong,
    dataTooLarge,
    unsupported,
};

struct EvEntry
{
    std::string name;
    std::vector<uint8_t> data;
};

/** @brief Persistent key-value store for BIOS environment variables.
 *
 *  Image format (little-endian):
 *  @code
 *  [4B magic "EVS1"][4B count]
 *  Repeated count times:
 *    [32B name (null-padded)][2B dataLen][dataLen bytes]
 *  @endcode
 *
 *  The primary copy lives in the "EVST" region of the BMC SRAM, which keeps
 *  its content across BMC reboots and firmware updates as long as the board
 *  has power. The region holds two slots, each
 *  @code
 *  [4B sequence][4B image length][4B CRC32][image]
 *  @endcode
 *  with the CRC32 over the sequence, the length and the image. Every change
 *  goes to the older slot, so an interrupted write leaves the other one
 *  intact. The image is also mirrored to a file, which is written after the
 *  slot and therefore holds the image of the newest or, after a reset in
 *  between, of the other slot. The file is used when the SRAM holds no
 *  valid copy, or when it matches neither slot, because then a BMC image
 *  without the SRAM copy changed it.
 *
 *  A change that cannot be persisted is rolled back, so the in-memory
 *  store always matches what the host would read back after a restart.
 */
class EvStorage
{
  public:
    explicit EvStorage(std::filesystem::path path = "/var/lib/chif/evs.dat",
                       std::filesystem::path sramPath = {});

    /** @brief Called after every successful change.
     *
     *  The argument is the name of the changed EV, or an empty name when
     *  all EVs were deleted.
     */
    using ChangeCallback = std::function<void(std::string_view name)>;
    void addChangeCallback(ChangeCallback callback);

    /** @brief Loads the store.
     *
     *  @return false if the only copy is corrupt. The store is empty then.
     */
    [[nodiscard]] bool load();

    const EvEntry* find(std::string_view name) const noexcept;

    std::span<const EvEntry> entries() const noexcept
    {
        return entryList;
    }

    /** @brief Adds or replaces an EV.
     *
     *  @return Nothing on success, otherwise
     *          - EvError::nameTooLong: the name is empty or does not fit
     *            with its NUL.
     *          - EvError::dataTooLarge: the data exceeds maxEvDataSize or
     *            the store is full.
     *          - EvError::deviceError: the change could not be persisted.
     */
    std::expected<void, EvError> set(std::string_view name,
                                     std::span<const uint8_t> data);

    /** @brief Removes an EV.
     *
     *  @return Nothing on success, otherwise
     *          - EvError::noSuchEv: no EV with that name.
     *          - EvError::deviceError: the change could not be persisted.
     */
    std::expected<void, EvError> remove(std::string_view name);

    /** @brief Removes all EVs.
     *
     *  @return Nothing on success, or EvError::deviceError if the change
     *          could not be persisted.
     */
    std::expected<void, EvError> clear();

    size_t count() const noexcept
    {
        return entryList.size();
    }

    size_t remainingSize() const noexcept;

    static constexpr size_t maxSize() noexcept
    {
        return maxEvFileSize;
    }

    /** @brief Returns the serialized image size of the given entries. */
    static size_t imageSize(std::span<const EvEntry> entries) noexcept;

    /** @brief Encodes the EVS1 image. */
    static std::vector<uint8_t> serialize(std::span<const EvEntry> entries);

    /** @brief Decodes the EVS1 image.
     *
     *  @return The entries, or std::nullopt for a malformed image.
     */
    static std::optional<std::vector<EvEntry>> parse(
        std::span<const uint8_t> image);

  private:
    struct SramSlot
    {
        uint32_t sequence;
        uint32_t crc; ///< CRC32 of the image only.
        std::vector<uint8_t> image;
        std::vector<EvEntry> entries;
    };

    static std::optional<SramSlot> readSramSlot(const UniqueFd& fd,
                                                off_t regionBase, size_t slot);

    /** @brief Reads both SRAM slots.
     *
     *  @return The newest valid slot and the image CRC of the other one, if
     *          valid.
     */
    std::pair<std::optional<SramSlot>, std::optional<uint32_t>> loadSram();
    bool saveSram(std::span<const uint8_t> image);
    std::optional<std::vector<uint8_t>> readFile() const;
    bool saveFile(std::span<const uint8_t> image);

    /** @brief Persists the current entries.
     *
     *  On failure, the caller rolls back.
     */
    bool save();
    std::expected<void, EvError> notify(std::string_view name);

    std::vector<EvEntry>::iterator findMutable(std::string_view name);

    std::filesystem::path path;
    std::filesystem::path sramPath;
    std::optional<off_t> sramBase;
    uint32_t sramSequence = 0;
    size_t sramNextSlot = 0;
    std::vector<EvEntry> entryList;
    std::vector<ChangeCallback> changeCallbacks;
};

} // namespace chif
