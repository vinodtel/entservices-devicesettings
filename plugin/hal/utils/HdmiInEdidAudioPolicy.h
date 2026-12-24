#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <vector>

namespace hal {
namespace edid {

    // Audio policy applied to the EDID advertised on the HDMI inputs of a TV.
    // AIDL has no direct equivalent of dsSetAudioAtmosOutputMode()/dsSetSAD():
    // middleware edits the CTA-861 Audio Data Block of the default EDID and
    // pushes it with IHDMIInputController::setEDID(). The HDMI-input adapter
    // owns the controllers, so it registers a writer that re-applies the EDID.
    class HdmiInEdidAudioPolicy {
    public:
        using Writer = std::function<bool()>;

        static constexpr size_t kBlockSize = 128;
        static constexpr uint8_t kCtaExtensionTag = 0x02;
        static constexpr uint8_t kAudioDataBlockTag = 1;
        static constexpr size_t kMaxDataBlockPayload = 31;
        static constexpr size_t kSadSize = 3;
        static constexpr uint8_t kFormatEac3 = 10;   // E-AC-3 (byte 3 bit 0 = JOC/Atmos)
        static constexpr uint8_t kFormatMat = 12;    // MAT/TrueHD (byte 3 bit 0 = Atmos)

        static HdmiInEdidAudioPolicy& Instance()
        {
            static HdmiInEdidAudioPolicy instance;
            return instance;
        }

        void SetAtmosEnabled(bool enabled)
        {
            std::lock_guard<std::mutex> lock(_stateLock);
            _atmosEnabled = enabled;
        }

        bool IsAtmosEnabled() const
        {
            std::lock_guard<std::mutex> lock(_stateLock);
            return _atmosEnabled;
        }

        // Empty list clears the override.
        bool SetSadOverride(const std::vector<uint8_t>& sads)
        {
            if ((sads.size() % kSadSize) != 0 || sads.size() > kMaxDataBlockPayload) {
                return false;
            }
            std::lock_guard<std::mutex> lock(_stateLock);
            _sadOverride = sads;
            _hasSadOverride = !sads.empty();
            return true;
        }

        void GetSadOverride(bool& present, std::vector<uint8_t>& sads) const
        {
            std::lock_guard<std::mutex> lock(_stateLock);
            present = _hasSadOverride;
            sads = _sadOverride;
        }

        void SetWriter(Writer writer)
        {
            std::lock_guard<std::mutex> lock(_writerLock);
            _writer = std::move(writer);
        }

        void ClearWriter()
        {
            std::lock_guard<std::mutex> lock(_writerLock);
            _writer = nullptr;
        }

        bool HasWriter() const
        {
            std::lock_guard<std::mutex> lock(_writerLock);
            return static_cast<bool>(_writer);
        }

        // Returns false when no writer is registered or the writer fails.
        bool Reapply()
        {
            std::lock_guard<std::mutex> lock(_writerLock);
            return _writer ? _writer() : false;
        }

        bool Apply(std::vector<uint8_t>& edid) const
        {
            bool atmosEnabled;
            bool hasOverride;
            std::vector<uint8_t> sads;
            {
                std::lock_guard<std::mutex> lock(_stateLock);
                atmosEnabled = _atmosEnabled;
                hasOverride = _hasSadOverride;
                sads = _sadOverride;
            }
            return Transform(edid, atmosEnabled, hasOverride, sads);
        }

        // Stateless transform, exposed for testing.
        static bool Transform(std::vector<uint8_t>& edid, bool atmosEnabled, bool hasOverride, const std::vector<uint8_t>& sads)
        {
            if (edid.size() < kBlockSize || (edid.size() % kBlockSize) != 0) {
                return false;
            }
            for (size_t base = kBlockSize; base + kBlockSize <= edid.size(); base += kBlockSize) {
                uint8_t* block = &edid[base];
                if (block[0] != kCtaExtensionTag) {
                    continue;
                }
                if (hasOverride && !ReplaceAudioDataBlock(block, sads)) {
                    return false;
                }
                if (!atmosEnabled) {
                    ClearAtmosBits(block);
                }
                FixChecksum(block);
            }
            return true;
        }

    private:
        HdmiInEdidAudioPolicy() = default;

        static size_t DataBlockEnd(const uint8_t* block)
        {
            size_t d = block[2];
            return (d < 4 || d > kBlockSize - 1) ? 4 : d;
        }

        static void ClearAtmosBits(uint8_t* block)
        {
            const size_t end = DataBlockEnd(block);
            size_t offset = 4;
            while (offset < end) {
                const uint8_t tag = block[offset] >> 5;
                const size_t len = block[offset] & 0x1F;
                if (offset + 1 + len > end) {
                    break;
                }
                if (tag == kAudioDataBlockTag) {
                    for (size_t s = offset + 1; s + kSadSize <= offset + 1 + len; s += kSadSize) {
                        const uint8_t format = (block[s] >> 3) & 0x0F;
                        if (format == kFormatEac3 || format == kFormatMat) {
                            block[s + 2] &= static_cast<uint8_t>(~0x01);
                        }
                    }
                }
                offset += 1 + len;
            }
        }

        static bool ReplaceAudioDataBlock(uint8_t* block, const std::vector<uint8_t>& sads)
        {
            const size_t end = DataBlockEnd(block);
            std::vector<uint8_t> dataBlocks;
            bool replaced = false;
            size_t offset = 4;
            while (offset < end) {
                const uint8_t tag = block[offset] >> 5;
                const size_t len = block[offset] & 0x1F;
                if (offset + 1 + len > end) {
                    return false;
                }
                if (tag == kAudioDataBlockTag) {
                    if (!replaced) {
                        AppendAudioDataBlock(dataBlocks, sads);
                        replaced = true;
                    }
                } else {
                    dataBlocks.insert(dataBlocks.end(), block + offset, block + offset + 1 + len);
                }
                offset += 1 + len;
            }
            if (!replaced) {
                std::vector<uint8_t> adb;
                AppendAudioDataBlock(adb, sads);
                dataBlocks.insert(dataBlocks.begin(), adb.begin(), adb.end());
            }

            std::vector<uint8_t> dtds;
            if (block[2] >= 4) {
                for (size_t dtd = block[2]; dtd + 18 <= kBlockSize - 1; dtd += 18) {
                    if (block[dtd] == 0 && block[dtd + 1] == 0) {
                        break;
                    }
                    dtds.insert(dtds.end(), block + dtd, block + dtd + 18);
                }
            }

            const size_t newD = 4 + dataBlocks.size();
            if (newD + dtds.size() > kBlockSize - 1 || newD > 0xFF) {
                return false;
            }
            uint8_t rebuilt[kBlockSize] = {};
            rebuilt[0] = block[0];
            rebuilt[1] = block[1];
            rebuilt[2] = static_cast<uint8_t>(dtds.empty() && dataBlocks.empty() ? 0 : newD);
            rebuilt[3] = block[3];
            std::copy(dataBlocks.begin(), dataBlocks.end(), rebuilt + 4);
            std::copy(dtds.begin(), dtds.end(), rebuilt + newD);
            std::copy(rebuilt, rebuilt + kBlockSize, block);
            return true;
        }

        static void AppendAudioDataBlock(std::vector<uint8_t>& out, const std::vector<uint8_t>& sads)
        {
            out.push_back(static_cast<uint8_t>((kAudioDataBlockTag << 5) | (sads.size() & 0x1F)));
            out.insert(out.end(), sads.begin(), sads.end());
        }

        static void FixChecksum(uint8_t* block)
        {
            uint32_t sum = 0;
            for (size_t i = 0; i < kBlockSize - 1; ++i) {
                sum += block[i];
            }
            block[kBlockSize - 1] = static_cast<uint8_t>((256 - (sum & 0xFF)) & 0xFF);
        }

        mutable std::mutex _stateLock;
        mutable std::mutex _writerLock;
        bool _atmosEnabled = true;
        bool _hasSadOverride = false;
        std::vector<uint8_t> _sadOverride;
        Writer _writer;
    };

} // namespace edid
} // namespace hal
