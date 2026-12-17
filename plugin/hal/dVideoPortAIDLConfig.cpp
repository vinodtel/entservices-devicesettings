#include "DeviceSettingsHALConfig.h"
#include "DeviceSettingsTypes.h"
#include "Module.h"
#include "hdmioutput_helper.h"

#include <com/rdk/hal/hdmioutput/Capabilities.h>
#include <com/rdk/hal/hdmioutput/VIC.h>

#include <algorithm>
#include <set>
#include <sstream>
#include <utility>
#include <vector>

namespace HdmiOutputConfig = com::rdk::hal::hdmioutput;

namespace {

struct AidlVideoPortOutput {
    int32_t id;
    std::vector<HdmiOutputConfig::VIC> supportedVics;
    bool hdcpSupported;
};

struct AidlVicResolutionEntry {
    HdmiOutputConfig::VIC vic;
    const char* name;
    VideoResolution pixelResolution;
    VideoAspectRatio aspectRatio;
    VideoFrameRate frameRate;
    bool interlaced;
};

const AidlVicResolutionEntry kAidlVicTable[] = {
    { HdmiOutputConfig::VIC::VIC3_720_480_P_60_16_9,     "480p",    VideoResolution::DS_VIDEO_PIXELRES_720X480,   VideoAspectRatio::DS_VIDEO_ASPECT_RATIO_16X9, VideoFrameRate::DS_VIDEO_FRAMERATE_60, false },
    { HdmiOutputConfig::VIC::VIC18_720_576_P_50_16_9,    "576p50",  VideoResolution::DS_VIDEO_PIXELRES_720X576,   VideoAspectRatio::DS_VIDEO_ASPECT_RATIO_16X9, VideoFrameRate::DS_VIDEO_FRAMERATE_50, false },
    { HdmiOutputConfig::VIC::VIC4_1280_720_P_60_16_9,    "720p",    VideoResolution::DS_VIDEO_PIXELRES_1280X720,  VideoAspectRatio::DS_VIDEO_ASPECT_RATIO_16X9, VideoFrameRate::DS_VIDEO_FRAMERATE_60, false },
    { HdmiOutputConfig::VIC::VIC19_1280_720_P_50_16_9,   "720p50",  VideoResolution::DS_VIDEO_PIXELRES_1280X720,  VideoAspectRatio::DS_VIDEO_ASPECT_RATIO_16X9, VideoFrameRate::DS_VIDEO_FRAMERATE_50, false },
    { HdmiOutputConfig::VIC::VIC5_1920_1080_I_60_16_9,   "1080i",   VideoResolution::DS_VIDEO_PIXELRES_1920X1080, VideoAspectRatio::DS_VIDEO_ASPECT_RATIO_16X9, VideoFrameRate::DS_VIDEO_FRAMERATE_60, true  },
    { HdmiOutputConfig::VIC::VIC20_1920_1080_I_50_16_9,  "1080i50", VideoResolution::DS_VIDEO_PIXELRES_1920X1080, VideoAspectRatio::DS_VIDEO_ASPECT_RATIO_16X9, VideoFrameRate::DS_VIDEO_FRAMERATE_50, true  },
    { HdmiOutputConfig::VIC::VIC16_1920_1080_P_60_16_9,  "1080p",   VideoResolution::DS_VIDEO_PIXELRES_1920X1080, VideoAspectRatio::DS_VIDEO_ASPECT_RATIO_16X9, VideoFrameRate::DS_VIDEO_FRAMERATE_60, false },
    { HdmiOutputConfig::VIC::VIC32_1920_1080_P_24_16_9,  "1080p24", VideoResolution::DS_VIDEO_PIXELRES_1920X1080, VideoAspectRatio::DS_VIDEO_ASPECT_RATIO_16X9, VideoFrameRate::DS_VIDEO_FRAMERATE_24, false },
    { HdmiOutputConfig::VIC::VIC33_1920_1080_P_25_16_9,  "1080p25", VideoResolution::DS_VIDEO_PIXELRES_1920X1080, VideoAspectRatio::DS_VIDEO_ASPECT_RATIO_16X9, VideoFrameRate::DS_VIDEO_FRAMERATE_25, false },
    { HdmiOutputConfig::VIC::VIC34_1920_1080_P_30_16_9,  "1080p30", VideoResolution::DS_VIDEO_PIXELRES_1920X1080, VideoAspectRatio::DS_VIDEO_ASPECT_RATIO_16X9, VideoFrameRate::DS_VIDEO_FRAMERATE_30, false },
    { HdmiOutputConfig::VIC::VIC31_1920_1080_P_50_16_9,  "1080p50", VideoResolution::DS_VIDEO_PIXELRES_1920X1080, VideoAspectRatio::DS_VIDEO_ASPECT_RATIO_16X9, VideoFrameRate::DS_VIDEO_FRAMERATE_50, false },
    { HdmiOutputConfig::VIC::VIC93_3840_2160_P_24_16_9,  "2160p24", VideoResolution::DS_VIDEO_PIXELRES_3840X2160, VideoAspectRatio::DS_VIDEO_ASPECT_RATIO_16X9, VideoFrameRate::DS_VIDEO_FRAMERATE_24, false },
    { HdmiOutputConfig::VIC::VIC94_3840_2160_P_25_16_9,  "2160p25", VideoResolution::DS_VIDEO_PIXELRES_3840X2160, VideoAspectRatio::DS_VIDEO_ASPECT_RATIO_16X9, VideoFrameRate::DS_VIDEO_FRAMERATE_25, false },
    { HdmiOutputConfig::VIC::VIC95_3840_2160_P_30_16_9,  "2160p30", VideoResolution::DS_VIDEO_PIXELRES_3840X2160, VideoAspectRatio::DS_VIDEO_ASPECT_RATIO_16X9, VideoFrameRate::DS_VIDEO_FRAMERATE_30, false },
    { HdmiOutputConfig::VIC::VIC96_3840_2160_P_50_16_9,  "2160p50", VideoResolution::DS_VIDEO_PIXELRES_3840X2160, VideoAspectRatio::DS_VIDEO_ASPECT_RATIO_16X9, VideoFrameRate::DS_VIDEO_FRAMERATE_50, false },
    { HdmiOutputConfig::VIC::VIC97_3840_2160_P_60_16_9,  "2160p",   VideoResolution::DS_VIDEO_PIXELRES_3840X2160, VideoAspectRatio::DS_VIDEO_ASPECT_RATIO_16X9, VideoFrameRate::DS_VIDEO_FRAMERATE_60, false },
};

bool AidlOutputSupports(const AidlVideoPortOutput& output, const AidlVicResolutionEntry& resolution)
{
    return std::find(output.supportedVics.begin(), output.supportedVics.end(), resolution.vic)
        != output.supportedVics.end();
}

bool GetAidlVideoPortOutputs(std::vector<AidlVideoPortOutput>& outputs)
{
    outputs.clear();
    auto& helper = HdmiOutputHelper::Instance();
    std::vector<int32_t> outputIds;
    if (!helper.GetOutputIds(outputIds) || outputIds.empty()) {
        DSLOG_WARN("HDMI Output AIDL returned no output IDs for config population");
        return false;
    }

    const std::vector<HdmiOutputConfig::VIC> fallbackVics = {
        HdmiOutputConfig::VIC::VIC4_1280_720_P_60_16_9,
        HdmiOutputConfig::VIC::VIC16_1920_1080_P_60_16_9,
        HdmiOutputConfig::VIC::VIC97_3840_2160_P_60_16_9
    };

    outputs.reserve(outputIds.size());
    for (const int32_t id : outputIds) {
        AidlVideoPortOutput output { id, {}, false };
        HdmiOutputConfig::Capabilities capabilities;
        if (helper.GetOutputCapabilities(id, capabilities)) {
            output.supportedVics = capabilities.supportedVICs;
            output.hdcpSupported = !capabilities.supportedHDCPProtocolVersions.empty();
        } else {
            DSLOG_WARN("Failed to read HDMI Output capabilities for id=%d; using baseline config", id);
        }

        if (output.supportedVics.empty()) {
            output.supportedVics = fallbackVics;
            DSLOG_WARN("No HDMI VIC capabilities reported for id=%d; using baseline VICs", id);
        }
        outputs.push_back(std::move(output));
    }
    return true;
}

std::vector<const AidlVicResolutionEntry*> CollectAidlVideoPortResolutions(
    const std::vector<AidlVideoPortOutput>& outputs)
{
    std::vector<const AidlVicResolutionEntry*> resolutions;
    std::set<std::string> seenNames;
    for (const auto& resolution : kAidlVicTable) {
        const bool supported = std::any_of(outputs.begin(), outputs.end(),
            [&resolution](const AidlVideoPortOutput& output) { return AidlOutputSupports(output, resolution); });
        if (supported && seenNames.insert(resolution.name).second) {
            resolutions.push_back(&resolution);
        }
    }
    return resolutions;
}

std::string ResolveAidlDefaultResolution(const AidlVideoPortOutput& output)
{
    const char* tvCandidates[] = { "2160p", "1080p", "720p", "480p" };
    const char* stbCandidates[] = { "1080p", "720p", "2160p", "480p" };
    const char** candidates = (profileType == TV) ? tvCandidates : stbCandidates;
    for (size_t i = 0; i < 4; ++i) {
        for (const auto& resolution : kAidlVicTable) {
            if (resolution.name == std::string(candidates[i]) && AidlOutputSupports(output, resolution)) {
                return resolution.name;
            }
        }
    }
    for (const auto& resolution : kAidlVicTable) {
        if (AidlOutputSupports(output, resolution)) {
            return resolution.name;
        }
    }
    return std::string();
}

} // namespace

namespace DeviceSettingsHAL {

bool PopulateVideoPortConfigFromAIDL(
    std::vector<VideoPortTypeConfig>& videoPortTypes,
    std::vector<VideoPortPortConfig>& videoPorts)
{
    std::vector<AidlVideoPortOutput> outputs;
    if (!GetAidlVideoPortOutputs(outputs)) {
        return false;
    }

    VideoPortTypeConfig typeConfig;
    typeConfig.typeId = VideoPortType::DS_VIDEO_PORT_TYPE_HDMI;
    typeConfig.name = "HDMI";
    typeConfig.dtcpSupported = false;
    typeConfig.hdcpSupported = std::any_of(outputs.begin(), outputs.end(),
        [](const AidlVideoPortOutput& output) { return output.hdcpSupported; });
    typeConfig.restrictedResolution = -1;
    std::ostringstream resolutionNames;
    const auto resolutions = CollectAidlVideoPortResolutions(outputs);
    for (size_t i = 0; i < resolutions.size(); ++i) {
        if (i != 0) {
            resolutionNames << ',';
        }
        resolutionNames << resolutions[i]->name;
    }
    typeConfig.supportedResolutionNames = resolutionNames.str();
    videoPortTypes.push_back(typeConfig);

    for (size_t i = 0; i < outputs.size(); ++i) {
        VideoPortPortConfig portConfig;
        portConfig.videoPortType = VideoPortType::DS_VIDEO_PORT_TYPE_HDMI;
        portConfig.videoPortIndex = static_cast<int32_t>(i);
        portConfig.connectedAudioPortType = static_cast<int32_t>(AudioPortType::AUDIO_PORT_TYPE_HDMI);
        portConfig.connectedAudioPortIndex = static_cast<int32_t>(i);
        portConfig.defaultResolution = ResolveAidlDefaultResolution(outputs[i]);
        videoPorts.push_back(portConfig);
    }
    DSLOG_INFO("Built AIDL VideoPort config (types=%zu ports=%zu)", videoPortTypes.size(), videoPorts.size());
    return true;
}

bool PopulateVideoPortResolutionsFromAIDL(
    const VideoPortType videoPortType,
    std::vector<VideoPortResolution>& resolutions)
{
    if (videoPortType != VideoPortType::DS_VIDEO_PORT_TYPE_HDMI) {
        return true;
    }
    std::vector<AidlVideoPortOutput> outputs;
    if (!GetAidlVideoPortOutputs(outputs)) {
        return false;
    }
    for (const auto* entry : CollectAidlVideoPortResolutions(outputs)) {
        VideoPortResolution resolution;
        resolution.name = entry->name;
        resolution.pixelResolution = entry->pixelResolution;
        resolution.aspectRatio = entry->aspectRatio;
        resolution.stereoScopicMode = VideoStereoScopicMode::DS_VIDEO_SSMODE_2D;
        resolution.frameRate = entry->frameRate;
        resolution.interlaced = entry->interlaced;
        resolutions.push_back(resolution);
    }
    DSLOG_INFO("Built AIDL VideoPort resolution config (resolutions=%zu)", resolutions.size());
    return true;
}

bool PopulateVideoDeviceConfigFromAIDL(std::vector<VideoDeviceConfigInfo>& videoDeviceConfigs)
{
    std::vector<AidlVideoPortOutput> outputs;
    if (!GetAidlVideoPortOutputs(outputs)) {
        return false;
    }
    VideoDeviceConfigInfo config;
    config.numSupportedDFCs = 2;
    config.supportedDFCsMask =
        (1u << static_cast<uint32_t>(VideoDeviceZoom::DS_VIDEO_DEVICE_ZOOM_NONE)) |
        (1u << static_cast<uint32_t>(VideoDeviceZoom::DS_VIDEO_DEVICE_ZOOM_FULL));
    config.defaultDFC = VideoDeviceZoom::DS_VIDEO_DEVICE_ZOOM_FULL;
    videoDeviceConfigs.push_back(config);
    DSLOG_INFO("Built AIDL VideoDevice config metadata");
    return true;
}

} // namespace DeviceSettingsHAL
