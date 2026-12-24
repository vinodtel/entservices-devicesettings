/*
 * Copyright 2026 RDK Management
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */
#include "dAudioAIDLImpl.h"

#include <binder/IServiceManager.h>
#include <binder/ProcessState.h>
#include <com/rdk/hal/audiomixer/IAudioMixerManager.h>
#include <com/rdk/hal/audiomixer/BnAudioMixerEventListener.h>
#include <com/rdk/hal/audiomixer/BnAudioOutputPortListener.h>
#include <com/rdk/hal/audiomixer/BnAudioOutputPortControllerListener.h>
#include <com/rdk/hal/audiomixer/ConnectionState.h>
#include <com/rdk/hal/audiomixer/Property.h>
#include "utils/HdmiInEdidAudioPolicy.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <list>

namespace Mixer = com::rdk::hal::audiomixer;
namespace Decoder = com::rdk::hal::audiodecoder;
namespace Sink = com::rdk::hal::audiosink;
using EdidPolicy = hal::edid::HdmiInEdidAudioPolicy;
using PropertyValue = com::rdk::hal::PropertyValue;
using Value = PropertyValue::Value;
using Property = Mixer::OutputPortProperty;
using Format = Mixer::OutputFormat;
using Dap = Mixer::IDolbyMs12_2_6_Dap;
using DapCaps = Mixer::DolbyMs12_2_6_DapCapabilities;
using AudioInterface = WPEFramework::Exchange::IDeviceSettingsAudio;

namespace {
uint32_t Result(const android::binder::Status& status, const char* operation, bool applied = true)
{
    if (status.isOk() && applied) {
        return WPEFramework::Core::ERROR_NONE;
    }
    DSLOG_ERR("%s failed: %s, applied=%d", operation, status.toString8().c_str(), applied);
    return status.exceptionCode() == android::binder::Status::EX_UNSUPPORTED_OPERATION
        ? WPEFramework::Core::ERROR_NOT_SUPPORTED : WPEFramework::Core::ERROR_GENERAL;
}

uint32_t Invalid(const char* operation)
{
    DSLOG_ERR("%s: invalid argument or property value", operation);
    return WPEFramework::Core::ERROR_BAD_REQUEST;
}

template <Value::Tag Tag, typename T>
PropertyValue MakeValue(const T& value)
{
    PropertyValue result;
    result.value = Value::make<Tag>(value);
    return result;
}

template <Value::Tag Tag, typename T>
uint32_t Extract(const PropertyValue& property, T& result)
{
    if (!property.value || property.value->getTag() != Tag) {
        return Invalid("AIDL property type");
    }
    result = property.value->get<Tag>();
    return WPEFramework::Core::ERROR_NONE;
}

bool PortType(Mixer::OutputPortType type, AudioPortType& result)
{
    switch (type) {
    case Mixer::OutputPortType::HDMI: result = AudioPortType::AUDIO_PORT_TYPE_HDMI; return true;
    case Mixer::OutputPortType::SPDIF:
    case Mixer::OutputPortType::OPTICAL: result = AudioPortType::AUDIO_PORT_TYPE_SPDIF; return true;
    case Mixer::OutputPortType::SPEAKERS: result = AudioPortType::AUDIO_PORT_TYPE_SPEAKER; return true;
    case Mixer::OutputPortType::ARC:
    case Mixer::OutputPortType::EARC: result = AudioPortType::AUDIO_PORT_TYPE_HDMIARC; return true;
    case Mixer::OutputPortType::COMPOSITE: result = AudioPortType::AUDIO_PORT_TYPE_LR; return true;
    default: return false;
    }
}

bool ToStereoMode(Format format, AudioStereoMode& mode)
{
    switch (format) {
    case Format::PCM_STEREO: mode = AudioStereoMode::AUDIO_STEREO_STEREO; return true;
    case Format::PCM_MULTICHANNEL: mode = AudioStereoMode::AUDIO_STEREO_SURROUND; return true;
    case Format::PASSTHROUGH: mode = AudioStereoMode::AUDIO_STEREO_PASSTHROUGH; return true;
    case Format::AC3: mode = AudioStereoMode::AUDIO_STEREO_DD; return true;
    case Format::EAC3: mode = AudioStereoMode::AUDIO_STEREO_DDPLUS; return true;
    default: return false;
    }
}

bool OutputFormat(AudioStereoMode mode, Format& format)
{
    switch (mode) {
    case AudioStereoMode::AUDIO_STEREO_STEREO: format = Format::PCM_STEREO; return true;
    case AudioStereoMode::AUDIO_STEREO_SURROUND: format = Format::PCM_MULTICHANNEL; return true;
    case AudioStereoMode::AUDIO_STEREO_PASSTHROUGH: format = Format::PASSTHROUGH; return true;
    case AudioStereoMode::AUDIO_STEREO_DD: format = Format::AC3; return true;
    case AudioStereoMode::AUDIO_STEREO_DDPLUS: format = Format::EAC3; return true;
    default: return false;
    }
}

AudioFormat ContentFormat(Decoder::Codec codec)
{
    switch (codec) {
    case Decoder::Codec::PCM: return AudioFormat::AUDIO_FORMAT_PCM;
    case Decoder::Codec::DOLBY_AC3: return AudioFormat::AUDIO_FORMAT_DOLBY_AC3;
    case Decoder::Codec::DOLBY_AC3_PLUS: return AudioFormat::AUDIO_FORMAT_DOLBY_EAC3;
    case Decoder::Codec::DOLBY_AC3_PLUS_JOC: return AudioFormat::AUDIO_FORMAT_DOLBY_EAC3_ATMOS;
    case Decoder::Codec::DOLBY_AC4: return AudioFormat::AUDIO_FORMAT_DOLBY_AC4;
    case Decoder::Codec::DOLBY_MAT:
    case Decoder::Codec::DOLBY_MAT2: return AudioFormat::AUDIO_FORMAT_DOLBY_MAT;
    case Decoder::Codec::DOLBY_TRUEHD: return AudioFormat::AUDIO_FORMAT_DOLBY_TRUEHD;
    case Decoder::Codec::AAC_LC:
    case Decoder::Codec::HE_AAC:
    case Decoder::Codec::HE_AAC2: return AudioFormat::AUDIO_FORMAT_AAC;
    case Decoder::Codec::VORBIS: return AudioFormat::AUDIO_FORMAT_VORBIS;
    case Decoder::Codec::WMA: return AudioFormat::AUDIO_FORMAT_WMA;
    default: return AudioFormat::AUDIO_FORMAT_UNKNOWN;
    }
}

float DuckedVolume(float requested, AudioDuckingType type, uint8_t level)
{
    return type == AudioDuckingType::AUDIO_DUCKINGTYPE_RELATIVE
        ? requested * level / 100.0f : std::min(requested, static_cast<float>(level));
}
}

struct dAudioAIDLImpl::Events {
    std::recursive_mutex lock;
    CallbackBundle callbacks;
};

class dAudioAIDLImpl::PortListener : public Mixer::BnAudioOutputPortListener {
public:
    PortListener(std::shared_ptr<Events> events, AudioPortType type, uint32_t index)
        : _events(std::move(events)), _type(type), _index(index) {}

    android::binder::Status onPropertyChanged(Property property, const PropertyValue& value) override
    {
        std::lock_guard<std::recursive_mutex> guard(_events->lock);
        const auto& callbacks = _events->callbacks;
        if (property == Property::CONNECTION_STATE) {
            int32_t state;
            if (Extract<Value::intValue>(value, state) == WPEFramework::Core::ERROR_NONE
                && (state == static_cast<int32_t>(Mixer::ConnectionState::CONNECTED)
                    || state == static_cast<int32_t>(Mixer::ConnectionState::DISCONNECTED))
                && callbacks.OnAudioOutHotPlug) {
                callbacks.OnAudioOutHotPlug(_type, _index, state == static_cast<int32_t>(Mixer::ConnectionState::CONNECTED));
            }
        } else if (property == Property::OUTPUT_FORMAT) {
            int32_t format;
            AudioStereoMode mode;
            if (Extract<Value::intValue>(value, format) == WPEFramework::Core::ERROR_NONE
                && ToStereoMode(static_cast<Format>(format), mode) && callbacks.OnAudioModeChanged) {
                callbacks.OnAudioModeChanged(_type, mode);
            }
        } else if (property == Property::VOLUME) {
            int32_t volume;
            if (Extract<Value::intValue>(value, volume) == WPEFramework::Core::ERROR_NONE
                && volume >= 0 && volume <= 100 && callbacks.OnAudioLevelChanged) {
                callbacks.OnAudioLevelChanged(static_cast<float>(volume));
            }
        } else if (property == Property::DOLBY_ATMOS_SUPPORT) {
            // Boolean sink capability: the DD+ stream tier cannot be represented (#881).
            bool supported;
            if (Extract<Value::booleanValue>(value, supported) == WPEFramework::Core::ERROR_NONE
                && callbacks.OnDolbyAtmosCapabilitiesChanged) {
                callbacks.OnDolbyAtmosCapabilitiesChanged(supported ? AudioInterface::AUDIO_DOLBY_ATMOS_METADATA
                    : AudioInterface::AUDIO_DOLBY_ATMOS_NOT_SUPPORTED, supported);
            }
        }
        return android::binder::Status::ok();
    }
private:
    std::shared_ptr<Events> _events;
    AudioPortType _type;
    uint32_t _index;
};

class dAudioAIDLImpl::ControllerListener : public Mixer::BnAudioOutputPortControllerListener {
public:
    android::binder::Status onStateChanged(Mixer::State, Mixer::State) override
    {
        return android::binder::Status::ok();
    }
};

namespace {
class MixerListener : public Mixer::BnAudioMixerEventListener {
public:
    explicit MixerListener(std::function<void(AudioFormat)> callback) : _callback(std::move(callback)) {}
    android::binder::Status onInputCodecChanged(int32_t, Decoder::Codec codec, Mixer::ContentType) override
    {
        _callback(ContentFormat(codec));
        return android::binder::Status::ok();
    }
    android::binder::Status onError(int32_t code, const android::String16& message) override
    {
        DSLOG_ERR("Audio mixer error %d: %s", code, android::String8(message).c_str());
        return android::binder::Status::ok();
    }
    android::binder::Status onStateChanged(Mixer::State, Mixer::State) override
    {
        return android::binder::Status::ok();
    }
private:
    std::function<void(AudioFormat)> _callback;
};

struct MixerRegistration {
    android::sp<Mixer::IAudioMixer> mixer;
    android::sp<MixerListener> listener;
    bool registered = false;
    ~MixerRegistration()
    {
        if (registered) {
            bool removed = false;
            auto status = mixer->unregisterEventListener(listener, &removed);
            Result(status, "unregister mixer listener", removed);
        }
    }
};
}

struct dAudioAIDLImpl::Device {
    int32_t handle;
    AudioPortType type;
    int32_t index;
    std::shared_ptr<MixerRegistration> mixer;
    android::sp<Mixer::IAudioOutputPort> port;
    android::sp<Mixer::IAudioOutputPortController> controller;
    android::sp<PortListener> listener;
    android::sp<ControllerListener> controllerListener;
    Mixer::OutputPortCapabilities caps;
    std::mutex controlLock;
    std::mutex volumeLock;
    bool ducking = false;
    AudioDuckingType duckingType = AudioDuckingType::AUDIO_DUCKINGTYPE_ABSOLUTE;
    uint8_t duckingLevel = 0;
    float requestedVolume = 0;
    bool registered = false;
    ~Device()
    {
        if (registered) {
            bool removed = false;
            auto status = port->unregisterEventListener(listener, &removed);
            Result(status, "unregister output-port listener", removed);
        }
        if (controller != nullptr) {
            bool closed = false;
            auto status = port->close(controller, &closed);
            Result(status, "close output-port controller", closed);
        }
    }
};

dAudioAIDLImpl::dAudioAIDLImpl() : dAudioAIDLImpl(nullptr) {}

dAudioAIDLImpl::dAudioAIDLImpl(android::sp<Mixer::IAudioMixerManager> manager)
    : dAudioAIDLImpl(std::move(manager), nullptr, nullptr) {}

dAudioAIDLImpl::dAudioAIDLImpl(android::sp<Mixer::IAudioMixerManager> manager,
    android::sp<Decoder::IAudioDecoderManager> decoderManager, android::sp<Sink::IAudioSinkManager> sinkManager)
    : _manager(std::move(manager)), _decoderManager(std::move(decoderManager)), _sinkManager(std::move(sinkManager))
    , _events(std::make_shared<Events>()), _initialized(false) {}

dAudioAIDLImpl::~dAudioAIDLImpl()
{
    {
        std::lock_guard<std::recursive_mutex> guard(_events->lock);
        _events->callbacks = {};
    }
    _devices.clear();
}

void dAudioAIDLImpl::setAllCallbacks(const CallbackBundle bundle)
{
    std::lock_guard<std::recursive_mutex> guard(_events->lock);
    _events->callbacks = bundle;
}

void dAudioAIDLImpl::getPersistenceValue()
{
    std::lock_guard<std::recursive_mutex> guard(_persistenceLock);
    device::HostPersistence::getInstance().load();
}

void dAudioAIDLImpl::InitialiseHAL()
{
    std::lock_guard<std::mutex> initGuard(_initLock);
    if (_initialized) {
        return;
    }
    auto mixerManager = _manager;
    if (mixerManager == nullptr) {
        auto manager = android::defaultServiceManager();
        if (manager == nullptr) {
            DSLOG_ERR("Audio AIDL service manager unavailable");
            return;
        }
        auto binder = manager->checkService(android::String16(Mixer::IAudioMixerManager::serviceName().c_str()));
        mixerManager = android::interface_cast<Mixer::IAudioMixerManager>(binder);
        if (mixerManager == nullptr) {
            DSLOG_ERR("Audio mixer AIDL service unavailable");
            return;
        }
        android::ProcessState::self()->startThreadPool();
        // Decoder and sink managers only refine capability reporting; they are optional.
        std::lock_guard<std::mutex> guard(_adminLock);
        if (_decoderManager == nullptr) {
            _decoderManager = android::interface_cast<Decoder::IAudioDecoderManager>(
                manager->checkService(android::String16(Decoder::IAudioDecoderManager::serviceName().c_str())));
            if (_decoderManager == nullptr) {
                DSLOG_WARN("Audio decoder AIDL service unavailable; decoder capabilities not reported");
            }
        }
        if (_sinkManager == nullptr) {
            _sinkManager = android::interface_cast<Sink::IAudioSinkManager>(
                manager->checkService(android::String16(Sink::IAudioSinkManager::serviceName().c_str())));
            if (_sinkManager == nullptr) {
                DSLOG_WARN("Audio sink AIDL service unavailable; sink platform capabilities not reported");
            }
        }
    }
    std::vector<Mixer::IAudioMixer::Id> mixerIds;
    if (Result(mixerManager->getAudioMixerIds(&mixerIds), "getAudioMixerIds") != WPEFramework::Core::ERROR_NONE) {
        return;
    }
    std::vector<std::shared_ptr<Device>> devices;
    int32_t indices[AudioPortType::AUDIO_PORT_TYPE_MAX] = {};
    for (auto mixerId : mixerIds) {
        auto registration = std::make_shared<MixerRegistration>();
        if (Result(mixerManager->getAudioMixer(mixerId, &registration->mixer), "getAudioMixer") != WPEFramework::Core::ERROR_NONE
            || registration->mixer == nullptr) {
            DSLOG_ERR("Unable to acquire audio mixer");
            return;
        }
        auto events = _events;
        registration->listener = new MixerListener([events](AudioFormat format) {
            std::lock_guard<std::recursive_mutex> guard(events->lock);
            if (events->callbacks.OnAudioFormatUpdate) {
                events->callbacks.OnAudioFormatUpdate(format);
            }
        });
        auto status = registration->mixer->registerEventListener(registration->listener, &registration->registered);
        if (Result(status, "register mixer listener", registration->registered) != WPEFramework::Core::ERROR_NONE) {
            return;
        }
        std::vector<int32_t> ids;
        if (Result(registration->mixer->getAudioOutputPortIds(&ids), "getAudioOutputPortIds") != WPEFramework::Core::ERROR_NONE) {
            return;
        }
        for (auto id : ids) {
            auto device = std::make_shared<Device>();
            device->mixer = registration;
            if (Result(registration->mixer->getAudioOutputPort(id, &device->port), "getAudioOutputPort") != WPEFramework::Core::ERROR_NONE
                || device->port == nullptr) {
                DSLOG_ERR("Unable to acquire audio output port %d", id);
                return;
            }
            if (Result(device->port->getCapabilities(&device->caps), "get output-port capabilities") != WPEFramework::Core::ERROR_NONE) {
                return;
            }
            if (!PortType(device->caps.portType, device->type)) {
                DSLOG_WARN("No legacy port type for AIDL output %d, type=%d", id, static_cast<int32_t>(device->caps.portType));
                continue;
            }
            // AIDL port IDs are mixer-local; expose our own positive, instance-local handles.
            device->handle = static_cast<int32_t>(devices.size()) + 1;
            device->index = indices[device->type]++;
            device->listener = new PortListener(_events, device->type, device->index);
            status = device->port->registerEventListener(device->listener, &device->registered);
            if (Result(status, "register output-port listener", device->registered) != WPEFramework::Core::ERROR_NONE) {
                return;
            }
            devices.push_back(std::move(device));
        }
    }
    if (devices.empty()) {
        DSLOG_ERR("No supported AIDL audio output ports");
        return;
    }
    {
        std::lock_guard<std::mutex> guard(_adminLock);
        _devices = std::move(devices);
    }
    _initialized = true;
    std::lock_guard<std::recursive_mutex> guard(_events->lock);
    if (_events->callbacks.OnAudioPortStateChanged) {
        _events->callbacks.OnAudioPortStateChanged(AudioPortState::AUDIO_PORT_STATE_INITIALIZED);
    }
}

std::shared_ptr<dAudioAIDLImpl::Device> dAudioAIDLImpl::FindDevice(int32_t handle) const
{
    std::lock_guard<std::mutex> guard(_adminLock);
    for (const auto& device : _devices) {
        if (device->handle == handle) {
            return device;
        }
    }
    DSLOG_ERR("Invalid or uninitialized AIDL audio handle %d", handle);
    return nullptr;
}

uint32_t dAudioAIDLImpl::GetAudioPort(AudioPortType type, int32_t index, int32_t& handle)
{
    if (type >= AudioPortType::AUDIO_PORT_TYPE_MAX || index < 0) {
        return Invalid(__func__);
    }
    std::lock_guard<std::mutex> guard(_adminLock);
    for (const auto& device : _devices) {
        if (device->type == type && device->index == index) {
            handle = device->handle;
            return WPEFramework::Core::ERROR_NONE;
        }
    }
    DSLOG_ERR("AIDL audio port type=%d index=%d not found", type, index);
    return WPEFramework::Core::ERROR_BAD_REQUEST;
}

uint32_t dAudioAIDLImpl::ReadProperty(int32_t handle, Property property, PropertyValue& value) const
{
    auto device = FindDevice(handle);
    if (!device) {
        return WPEFramework::Core::ERROR_BAD_REQUEST;
    }
    if (std::find(device->caps.supportedProperties.begin(), device->caps.supportedProperties.end(), property)
        == device->caps.supportedProperties.end()) {
        return Unsupported(handle, "getProperty", "property not advertised by output port");
    }
    return Result(device->port->getProperty(property, &value), "get output-port property");
}

uint32_t dAudioAIDLImpl::OpenController(const std::shared_ptr<Device>& device)
{
    if (device->controller != nullptr) {
        return WPEFramework::Core::ERROR_NONE;
    }
    device->controllerListener = new ControllerListener();
    auto result = Result(device->port->open(device->controllerListener, &device->controller), "open output-port controller");
    if (result == WPEFramework::Core::ERROR_NONE && device->controller == nullptr) {
        DSLOG_ERR("Output-port open returned a null controller");
        return WPEFramework::Core::ERROR_GENERAL;
    }
    return result;
}

uint32_t dAudioAIDLImpl::WriteProperty(int32_t handle, Property property, const PropertyValue& value)
{
    auto device = FindDevice(handle);
    if (!device) {
        return WPEFramework::Core::ERROR_BAD_REQUEST;
    }
    if (std::find(device->caps.supportedProperties.begin(), device->caps.supportedProperties.end(), property)
        == device->caps.supportedProperties.end()) {
        return Unsupported(handle, "setProperty", "property not advertised by output port");
    }
    std::lock_guard<std::mutex> guard(device->controlLock);
    auto result = OpenController(device);
    if (result != WPEFramework::Core::ERROR_NONE) {
        return result;
    }
    bool applied = false;
    auto status = device->controller->setProperty(property, value, &applied);
    return Result(status, "set output-port property", applied);
}

uint32_t dAudioAIDLImpl::GetDap(int32_t handle, bool DapCaps::* support, android::sp<Dap>& dap)
{
    auto device = FindDevice(handle);
    if (!device) {
        return WPEFramework::Core::ERROR_BAD_REQUEST;
    }
    if (std::find(device->caps.supportedAQProcessors.begin(), device->caps.supportedAQProcessors.end(),
            Mixer::AQProcessor::DOLBY_MS12_2_6) == device->caps.supportedAQProcessors.end()) {
        return Unsupported(handle, "DAP", "Dolby MS12 2.6 not advertised");
    }
    std::lock_guard<std::mutex> guard(device->controlLock);
    auto result = OpenController(device);
    if (result != WPEFramework::Core::ERROR_NONE) {
        return result;
    }
    result = Result(device->controller->getDolbyMs12_2_6_Dap(&dap), "get Dolby MS12 DAP");
    if (result != WPEFramework::Core::ERROR_NONE) {
        return result;
    }
    if (dap == nullptr) {
        return Unsupported(handle, "DAP", "null Dolby MS12 DAP");
    }
    DapCaps caps;
    result = Result(dap->getCapabilities(&caps), "get DAP capabilities");
    if (result == WPEFramework::Core::ERROR_NONE && support != nullptr && !(caps.*support)) {
        return Unsupported(handle, "DAP", "control not advertised");
    }
    return result;
}

uint32_t dAudioAIDLImpl::Unsupported(int32_t handle, const char* operation, const char* reason) const
{
    DSLOG_WARN("%s: handle=%d not supported: %s", operation, handle, reason);
    return WPEFramework::Core::ERROR_NOT_SUPPORTED;
}

uint32_t dAudioAIDLImpl::SetAudioLevel(int32_t handle, float level)
{
    if (!std::isfinite(level) || level < 0 || level > 100) {
        return Invalid(__func__);
    }
    auto device = FindDevice(handle);
    if (!device) return WPEFramework::Core::ERROR_BAD_REQUEST;
    std::lock_guard<std::mutex> guard(device->volumeLock);
    float effectiveLevel = level;
    if (device->ducking) {
        effectiveLevel = DuckedVolume(level, device->duckingType, device->duckingLevel);
    }
    auto result = WriteProperty(handle, Property::VOLUME,
        MakeValue<Value::intValue>(static_cast<int32_t>(std::lround(effectiveLevel))));
    if (result == WPEFramework::Core::ERROR_NONE) device->requestedVolume = level;
    return result;
}

uint32_t dAudioAIDLImpl::SetAudioDucking(int32_t handle, AudioDuckingType type, AudioDuckingAction action, uint8_t level)
{
    if (type >= AudioDuckingType::AUDIO_DUCKINGTYPE_MAX
        || action >= AudioDuckingAction::AUDIO_DUCKINGACTION_MAX || level > 100) {
        return Invalid(__func__);
    }
    auto device = FindDevice(handle);
    if (!device) return WPEFramework::Core::ERROR_BAD_REQUEST;
    std::lock_guard<std::mutex> guard(device->volumeLock);
    const bool start = action == AudioDuckingAction::AUDIO_DUCKINGACTION_START;
    if (!start && !device->ducking) return WPEFramework::Core::ERROR_NONE;
    float requested = device->requestedVolume;
    if (!device->ducking) {
        auto result = GetAudioLevel(handle, requested);
        if (result != WPEFramework::Core::ERROR_NONE) return result;
    }
    const float effectiveLevel = start ? DuckedVolume(requested, type, level) : requested;
    auto result = WriteProperty(handle, Property::VOLUME,
        MakeValue<Value::intValue>(static_cast<int32_t>(std::lround(effectiveLevel))));
    if (result == WPEFramework::Core::ERROR_NONE) {
        device->requestedVolume = requested;
        device->ducking = start;
        device->duckingType = type;
        device->duckingLevel = level;
    }
    return result;
}

uint32_t dAudioAIDLImpl::GetAudioLevel(int32_t handle, float& level)
{
    PropertyValue value;
    auto result = ReadProperty(handle, Property::VOLUME, value);
    int32_t volume;
    if (result == WPEFramework::Core::ERROR_NONE) {
        result = Extract<Value::intValue>(value, volume);
        if (result == WPEFramework::Core::ERROR_NONE) {
            if (volume < 0 || volume > 100) {
                return Invalid(__func__);
            }
            level = static_cast<float>(volume);
        }
    }
    return result;
}

uint32_t dAudioAIDLImpl::SetAudioMute(int32_t handle, bool mute)
{
    return WriteProperty(handle, Property::MUTE, MakeValue<Value::booleanValue>(mute));
}

uint32_t dAudioAIDLImpl::IsAudioMuted(int32_t handle, bool& muted)
{
    PropertyValue value;
    auto result = ReadProperty(handle, Property::MUTE, value);
    return result == WPEFramework::Core::ERROR_NONE ? Extract<Value::booleanValue>(value, muted) : result;
}

uint32_t dAudioAIDLImpl::EnableAudioPort(int32_t handle, bool enable)
{
    return WriteProperty(handle, Property::ENABLED, MakeValue<Value::booleanValue>(enable));
}

uint32_t dAudioAIDLImpl::IsAudioPortEnabled(int32_t handle, bool& enabled)
{
    PropertyValue value;
    auto result = ReadProperty(handle, Property::ENABLED, value);
    return result == WPEFramework::Core::ERROR_NONE ? Extract<Value::booleanValue>(value, enabled) : result;
}

uint32_t dAudioAIDLImpl::IsAudioOutputConnected(int32_t handle, bool& connected)
{
    PropertyValue value;
    auto result = ReadProperty(handle, Property::CONNECTION_STATE, value);
    int32_t state;
    if (result == WPEFramework::Core::ERROR_NONE) {
        result = Extract<Value::intValue>(value, state);
        if (result == WPEFramework::Core::ERROR_NONE) {
            if (state != static_cast<int32_t>(Mixer::ConnectionState::CONNECTED)
                && state != static_cast<int32_t>(Mixer::ConnectionState::DISCONNECTED)) {
                DSLOG_ERR("Connection state is not settled: %d", state);
                return WPEFramework::Core::ERROR_UNAVAILABLE;
            }
            connected = state == static_cast<int32_t>(Mixer::ConnectionState::CONNECTED);
        }
    }
    return result;
}

uint32_t dAudioAIDLImpl::SetAudioDelay(int32_t handle, uint32_t delay)
{
    if (delay > static_cast<uint32_t>(std::numeric_limits<int32_t>::max())) {
        return Invalid(__func__);
    }
    return WriteProperty(handle, Property::DELAY_MS, MakeValue<Value::intValue>(static_cast<int32_t>(delay)));
}

uint32_t dAudioAIDLImpl::GetAudioDelay(int32_t handle, uint32_t& delay)
{
    PropertyValue value;
    auto result = ReadProperty(handle, Property::DELAY_MS, value);
    int32_t ms;
    if (result == WPEFramework::Core::ERROR_NONE) {
        result = Extract<Value::intValue>(value, ms);
        if (result == WPEFramework::Core::ERROR_NONE) {
            if (ms < 0) {
                return Invalid(__func__);
            }
            delay = static_cast<uint32_t>(ms);
        }
    }
    return result;
}

uint32_t dAudioAIDLImpl::GetAudioFormat(int32_t handle, AudioFormat& format)
{
    auto device = FindDevice(handle);
    if (!device) {
        return WPEFramework::Core::ERROR_BAD_REQUEST;
    }
    std::vector<Decoder::Codec> codecs;
    auto result = Result(device->mixer->mixer->getCurrentSourceCodecs(&codecs), "getCurrentSourceCodecs");
    if (result == WPEFramework::Core::ERROR_NONE) {
        if (codecs.empty()) {
            format = AudioFormat::AUDIO_FORMAT_NONE;
        } else if (std::all_of(codecs.begin(), codecs.end(), [&](Decoder::Codec codec) { return codec == codecs.front(); })) {
            format = ContentFormat(codecs.front());
        } else {
            return Unsupported(handle, __func__, "multiple active source codecs cannot be represented by one legacy format");
        }
    }
    return result;
}

uint32_t dAudioAIDLImpl::GetAudioEncoding(int32_t handle, AudioEncoding& encoding)
{
    PropertyValue value;
    auto result = ReadProperty(handle, Property::OUTPUT_FORMAT, value);
    int32_t format;
    if (result != WPEFramework::Core::ERROR_NONE) {
        return result;
    }
    result = Extract<Value::intValue>(value, format);
    if (result != WPEFramework::Core::ERROR_NONE) {
        return result;
    }
    switch (static_cast<Format>(format)) {
    case Format::PCM_STEREO:
    case Format::PCM_MULTICHANNEL: encoding = AudioEncoding::AUDIO_ENCODING_PCM; break;
    case Format::AC3: encoding = AudioEncoding::AUDIO_ENCODING_AC3; break;
    case Format::EAC3: encoding = AudioEncoding::AUDIO_ENCODING_EAC3; break;
    default: return Unsupported(handle, __func__, "configured format has no legacy encoding equivalent");
    }
    return WPEFramework::Core::ERROR_NONE;
}

uint32_t dAudioAIDLImpl::GetAudioFaderControl(int32_t handle, int32_t& balance)
{
    auto device = FindDevice(handle);
    if (!device) {
        return WPEFramework::Core::ERROR_BAD_REQUEST;
    }
    PropertyValue value;
    auto result = Result(device->mixer->mixer->getProperty(Mixer::Property::FADER_LEVEL, &value), "get fader level");
    return result == WPEFramework::Core::ERROR_NONE ? Extract<Value::intValue>(value, balance) : result;
}

namespace {
std::string PortName(AudioPortType type, int32_t index)
{
    const char* names[] = { "LR", "HDMI", "SPDIF", "SPEAKER", "HDMI_ARC", "HEADPHONE" };
    return std::string(names[type]) + std::to_string(index);
}

const char* ModeName(AudioStereoMode mode)
{
    switch (mode) {
    case AudioStereoMode::AUDIO_STEREO_STEREO: return "STEREO";
    case AudioStereoMode::AUDIO_STEREO_SURROUND: return "SURROUND";
    case AudioStereoMode::AUDIO_STEREO_PASSTHROUGH: return "PASSTHRU";
    case AudioStereoMode::AUDIO_STEREO_DD: return "DOLBYDIGITAL";
    case AudioStereoMode::AUDIO_STEREO_DDPLUS: return "DOLBYDIGITALPLUS";
    default: return "";
    }
}
}

uint32_t dAudioAIDLImpl::GetStereoMode(int32_t handle, AudioStereoMode& mode, bool persist)
{
    auto device = FindDevice(handle);
    if (!device) {
        return WPEFramework::Core::ERROR_BAD_REQUEST;
    }
    if (persist) {
        std::lock_guard<std::recursive_mutex> guard(_persistenceLock);
        const auto key = PortName(device->type, device->index) + ".AudioMode";
        std::string value;
        try {
            value = device::HostPersistence::getInstance().getProperty(key);
        } catch (const std::invalid_argument& error) {
            DSLOG_WARN("No user audio mode for %s: %s; checking defaults", key.c_str(), error.what());
            try {
                value = device::HostPersistence::getInstance().getDefaultProperty(key);
            } catch (const std::invalid_argument& defaultError) {
                DSLOG_ERR("No default audio mode for %s: %s", key.c_str(), defaultError.what());
                return WPEFramework::Core::ERROR_UNAVAILABLE;
            }
        }
        for (auto candidate : { AudioStereoMode::AUDIO_STEREO_STEREO, AudioStereoMode::AUDIO_STEREO_SURROUND,
                 AudioStereoMode::AUDIO_STEREO_PASSTHROUGH, AudioStereoMode::AUDIO_STEREO_DD, AudioStereoMode::AUDIO_STEREO_DDPLUS }) {
            if (value == ModeName(candidate)) {
                mode = candidate;
                return WPEFramework::Core::ERROR_NONE;
            }
        }
        return Invalid("persisted stereo mode");
    }
    PropertyValue value;
    auto result = ReadProperty(handle, Property::OUTPUT_FORMAT, value);
    int32_t format;
    if (result != WPEFramework::Core::ERROR_NONE) {
        return result;
    }
    result = Extract<Value::intValue>(value, format);
    if (result != WPEFramework::Core::ERROR_NONE) {
        return result;
    }
    return ToStereoMode(static_cast<Format>(format), mode) ? WPEFramework::Core::ERROR_NONE
        : Unsupported(handle, __func__, "AUTO or configured output format has no single legacy stereo mode");
}

uint32_t dAudioAIDLImpl::SetStereoMode(int32_t handle, AudioStereoMode mode, bool persist)
{
    Format format;
    if (!OutputFormat(mode, format)) {
        return Unsupported(handle, __func__, "MONO/UNKNOWN unresolved (#860), or invalid mode");
    }
    auto device = FindDevice(handle);
    if (!device) {
        return WPEFramework::Core::ERROR_BAD_REQUEST;
    }
    if (std::find(device->caps.supportedOutputFormats.begin(), device->caps.supportedOutputFormats.end(), format)
        == device->caps.supportedOutputFormats.end()) {
        return Unsupported(handle, __func__, "output format not advertised");
    }
    auto result = WriteProperty(handle, Property::OUTPUT_FORMAT, MakeValue<Value::intValue>(static_cast<int32_t>(format)));
    if (result == WPEFramework::Core::ERROR_NONE && persist) {
        result = Persist(PortName(device->type, device->index) + ".AudioMode", ModeName(mode));
    }
    return result;
}

uint32_t dAudioAIDLImpl::GetStereoAuto(int32_t handle, int32_t& mode)
{
    PropertyValue value;
    auto result = ReadProperty(handle, Property::OUTPUT_FORMAT, value);
    int32_t format;
    if (result == WPEFramework::Core::ERROR_NONE) {
        result = Extract<Value::intValue>(value, format);
        if (result == WPEFramework::Core::ERROR_NONE) {
            mode = format == static_cast<int32_t>(Format::AUTO) ? 1 : 0;
        }
    }
    return result;
}

uint32_t dAudioAIDLImpl::SetStereoAuto(int32_t handle, int32_t mode, bool persist)
{
    if (mode != 0 && mode != 1) {
        return Invalid(__func__);
    }
    auto device = FindDevice(handle);
    if (!device) {
        return WPEFramework::Core::ERROR_BAD_REQUEST;
    }
    uint32_t result;
    if (mode == 0) {
        AudioStereoMode manualMode;
        // Restore the user's manual selection, never guess a format when leaving AUTO.
        result = GetStereoMode(handle, manualMode, true);
        if (result != WPEFramework::Core::ERROR_NONE) {
            return result;
        }
        result = SetStereoMode(handle, manualMode, false);
    } else {
        if (std::find(device->caps.supportedOutputFormats.begin(), device->caps.supportedOutputFormats.end(), Format::AUTO)
            == device->caps.supportedOutputFormats.end()) {
            return Unsupported(handle, __func__, "AUTO not advertised");
        }
        result = WriteProperty(handle, Property::OUTPUT_FORMAT, MakeValue<Value::intValue>(static_cast<int32_t>(Format::AUTO)));
    }
    if (result == WPEFramework::Core::ERROR_NONE && persist) {
        result = Persist(PortName(device->type, device->index) + ".AudioMode.AUTO", mode ? "TRUE" : "FALSE");
    }
    return result;
}

uint32_t dAudioAIDLImpl::EnableARC(int32_t handle, AudioInterface::AudioARCStatus status)
{
    auto device = FindDevice(handle);
    if (!device) {
        return WPEFramework::Core::ERROR_BAD_REQUEST;
    }
    if (device->type != AudioPortType::AUDIO_PORT_TYPE_HDMIARC
        || (status.arcType != AudioInterface::AUDIO_ARCTYPE_ARC && status.arcType != AudioInterface::AUDIO_ARCTYPE_EARC)) {
        return Invalid(__func__);
    }
    if ((status.arcType == AudioInterface::AUDIO_ARCTYPE_EARC) != (device->caps.portType == Mixer::OutputPortType::EARC)) {
        return Unsupported(handle, __func__, "ARC/eARC transport selection is not an ENABLED property operation");
    }
    return EnableAudioPort(handle, status.status);
}

uint32_t dAudioAIDLImpl::ReadAtmosSupport(int32_t handle, bool& advertised, bool& supported) const
{
    advertised = false;
    supported = false;
    auto device = FindDevice(handle);
    if (!device) {
        return WPEFramework::Core::ERROR_BAD_REQUEST;
    }
    if (std::find(device->caps.supportedProperties.begin(), device->caps.supportedProperties.end(), Property::DOLBY_ATMOS_SUPPORT)
        == device->caps.supportedProperties.end()) {
        return WPEFramework::Core::ERROR_NONE;
    }
    advertised = true;
    PropertyValue value;
    auto status = ReadProperty(handle, Property::DOLBY_ATMOS_SUPPORT, value);
    return status == WPEFramework::Core::ERROR_NONE ? Extract<Value::booleanValue>(value, supported) : status;
}

std::vector<Decoder::Codec> dAudioAIDLImpl::DecoderCodecs() const
{
    android::sp<Decoder::IAudioDecoderManager> manager;
    {
        std::lock_guard<std::mutex> guard(_adminLock);
        manager = _decoderManager;
    }
    std::vector<Decoder::Codec> codecs;
    if (manager == nullptr) {
        return codecs;
    }
    std::vector<Decoder::IAudioDecoder::Id> ids;
    if (Result(manager->getAudioDecoderIds(&ids), "getAudioDecoderIds") != WPEFramework::Core::ERROR_NONE) {
        return codecs;
    }
    for (const auto& id : ids) {
        android::sp<Decoder::IAudioDecoder> decoder;
        Decoder::Capabilities caps;
        if (Result(manager->getAudioDecoder(id, &decoder), "getAudioDecoder") != WPEFramework::Core::ERROR_NONE || decoder == nullptr
            || Result(decoder->getCapabilities(&caps), "get audio decoder capabilities") != WPEFramework::Core::ERROR_NONE) {
            continue;
        }
        codecs.insert(codecs.end(), caps.supportedCodecs.begin(), caps.supportedCodecs.end());
    }
    return codecs;
}

bool dAudioAIDLImpl::SinkSupportsAtmos() const
{
    android::sp<Sink::IAudioSinkManager> manager;
    {
        std::lock_guard<std::mutex> guard(_adminLock);
        manager = _sinkManager;
    }
    Sink::PlatformCapabilities caps;
    return manager != nullptr
        && Result(manager->getPlatformCapabilities(&caps), "get audio sink platform capabilities") == WPEFramework::Core::ERROR_NONE
        && caps.supportsDolbyAtmos;
}

bool dAudioAIDLImpl::HasMs12(int32_t handle) const
{
    auto device = FindDevice(handle);
    return device && std::find(device->caps.supportedAQProcessors.begin(), device->caps.supportedAQProcessors.end(),
        Mixer::AQProcessor::DOLBY_MS12_2_6) != device->caps.supportedAQProcessors.end();
}

uint32_t dAudioAIDLImpl::GetAudioCapabilities(int32_t handle, int32_t& capabilities)
{
    auto device = FindDevice(handle);
    if (!device) {
        return WPEFramework::Core::ERROR_BAD_REQUEST;
    }
    int32_t result = AudioInterface::AUDIO_CAPS_NONE;
    for (auto format : device->caps.supportedOutputFormats) {
        if (format == Format::AC3) {
            result |= AudioInterface::AUDIO_CAPS_DOLBY_DIGITAL;
        } else if (format == Format::EAC3) {
            result |= AudioInterface::AUDIO_CAPS_DOLBY_DIGITAL_PLUS;
        }
    }
    for (auto codec : DecoderCodecs()) {
        if (codec == Decoder::Codec::DOLBY_AC3) {
            result |= AudioInterface::AUDIO_CAPS_DOLBY_DIGITAL;
        } else if (codec == Decoder::Codec::DOLBY_AC3_PLUS) {
            result |= AudioInterface::AUDIO_CAPS_DOLBY_DIGITAL_PLUS;
        } else if (codec == Decoder::Codec::DOLBY_AC3_PLUS_JOC) {
            result |= AudioInterface::AUDIO_CAPS_DOLBY_DIGITAL_PLUS | AudioInterface::AUDIO_CAPS_ATMOS;
        }
    }
    if (HasMs12(handle)) {
        result |= AudioInterface::AUDIO_CAPS_MS12;
    }
    bool advertised;
    bool atmos;
    auto status = ReadAtmosSupport(handle, advertised, atmos);
    if (status != WPEFramework::Core::ERROR_NONE) {
        return status;
    }
    if (atmos || SinkSupportsAtmos()) {
        result |= AudioInterface::AUDIO_CAPS_ATMOS;
    }
    capabilities = result;
    return WPEFramework::Core::ERROR_NONE;
}

uint32_t dAudioAIDLImpl::GetAudioMS12Capabilities(int32_t handle, int32_t& capabilities)
{
    android::sp<Dap> dap;
    auto result = GetDap(handle, nullptr, dap);
    if (result != WPEFramework::Core::ERROR_NONE) {
        return result;
    }
    DapCaps caps;
    result = Result(dap->getCapabilities(&caps), __func__);
    if (result == WPEFramework::Core::ERROR_NONE) {
        capabilities = AudioInterface::AUDIO_MS12_CAPABILITIES_NONE;
        if (caps.supportsVolumeModelerEnabled) capabilities |= AudioInterface::AUDIO_MS12_CAPABILITIES_DOLBYVOLUME;
        if (caps.supportsIntelligentEqualizerMode) capabilities |= AudioInterface::AUDIO_MS12_CAPABILITIES_INTELLIGENT_EQUALIZER;
        if (caps.supportsDialogueEnhancer) capabilities |= AudioInterface::AUDIO_MS12_CAPABILITIES_DIALOG_ENHANCER;
        if (caps.supportsVolumeLeveller) capabilities |= AudioInterface::AUDIO_MS12_CAPABILITIES_VOLUME_LEVELLER;
        if (caps.supportsBassEnhancer) capabilities |= AudioInterface::AUDIO_MS12_CAPABILITIES_BASE_ENHANCER;
        if (caps.supportsSurroundDecoderEnabled) capabilities |= AudioInterface::AUDIO_MS12_CAPABILITIES_SURROUND_DECODER;
        if (caps.supportsDynamicRangeControlMode) capabilities |= AudioInterface::AUDIO_MS12_CAPABILITIES_DRC_MODE;
        if (caps.supportsSurroundVirtualizer) capabilities |= AudioInterface::AUDIO_MS12_CAPABILITIES_SURROUND_VIRTUALIZER;
        if (caps.supportsMediaIntelligentSteering) capabilities |= AudioInterface::AUDIO_MS12_CAPABILITIES_MI_STEERING;
        if (caps.supportsGraphicEqualizerMode) capabilities |= AudioInterface::AUDIO_MS12_CAPABILITIES_GRAPHIC_EQUALIZER;
    }
    return result;
}

uint32_t dAudioAIDLImpl::SetAudioDialogEnhancement(int32_t handle, int32_t level)
{
    if (level < 0 || level > 12) return Invalid(__func__);
    android::sp<Dap> dap;
    auto result = GetDap(handle, &DapCaps::supportsDialogueEnhancer, dap);
    if (result == WPEFramework::Core::ERROR_NONE) result = Result(dap->setDialogueEnhancer(level), __func__);
    return result == WPEFramework::Core::ERROR_NONE ? Persist(ProfileProperty("EnhancerLevel"), std::to_string(level)) : result;
}

uint32_t dAudioAIDLImpl::GetAudioDialogEnhancement(int32_t handle, int32_t& level)
{
    android::sp<Dap> dap;
    auto result = GetDap(handle, &DapCaps::supportsDialogueEnhancer, dap);
    return result == WPEFramework::Core::ERROR_NONE ? Result(dap->getDialogueEnhancer(&level), __func__) : result;
}

uint32_t dAudioAIDLImpl::SetAudioBassEnhancer(int32_t handle, int32_t boost)
{
    if (boost < 0 || boost > 100) return Invalid(__func__);
    android::sp<Dap> dap;
    auto result = GetDap(handle, &DapCaps::supportsBassEnhancer, dap);
    if (result == WPEFramework::Core::ERROR_NONE) result = Result(dap->setBassEnhancer(boost), __func__);
    return result == WPEFramework::Core::ERROR_NONE ? Persist(ProfileProperty("BassBoost"), std::to_string(boost)) : result;
}

uint32_t dAudioAIDLImpl::GetAudioBassEnhancer(int32_t handle, int32_t& boost)
{
    android::sp<Dap> dap;
    auto result = GetDap(handle, &DapCaps::supportsBassEnhancer, dap);
    return result == WPEFramework::Core::ERROR_NONE ? Result(dap->getBassEnhancer(&boost), __func__) : result;
}

uint32_t dAudioAIDLImpl::EnableAudioSurroudDecoder(int32_t handle, bool enable)
{
    android::sp<Dap> dap;
    auto result = GetDap(handle, &DapCaps::supportsSurroundDecoderEnabled, dap);
    return result == WPEFramework::Core::ERROR_NONE ? Result(dap->setSurroundDecoderEnabled(enable), __func__) : result;
}

uint32_t dAudioAIDLImpl::IsAudioSurroudDecoderEnabled(int32_t handle, bool& enabled)
{
    android::sp<Dap> dap;
    auto result = GetDap(handle, &DapCaps::supportsSurroundDecoderEnabled, dap);
    return result == WPEFramework::Core::ERROR_NONE ? Result(dap->getSurroundDecoderEnabled(&enabled), __func__) : result;
}

uint32_t dAudioAIDLImpl::SetAudioMISteering(int32_t handle, bool enable)
{
    android::sp<Dap> dap;
    auto result = GetDap(handle, &DapCaps::supportsMediaIntelligentSteering, dap);
    return result == WPEFramework::Core::ERROR_NONE ? Result(dap->setMediaIntelligentSteering(enable), __func__) : result;
}

uint32_t dAudioAIDLImpl::GetAudioMISteering(int32_t handle, bool& enabled)
{
    android::sp<Dap> dap;
    auto result = GetDap(handle, &DapCaps::supportsMediaIntelligentSteering, dap);
    return result == WPEFramework::Core::ERROR_NONE ? Result(dap->getMediaIntelligentSteering(&enabled), __func__) : result;
}

uint32_t dAudioAIDLImpl::SetAudioIntelligentEqualizerMode(int32_t handle, int32_t mode)
{
    if (mode < 0 || mode > 6) return Invalid(__func__);
    android::sp<Dap> dap;
    auto result = GetDap(handle, &DapCaps::supportsIntelligentEqualizerMode, dap);
    return result == WPEFramework::Core::ERROR_NONE
        ? Result(dap->setIntelligentEqualizerMode(static_cast<Mixer::DolbyMs12_2_6_IeqMode>(mode)), __func__) : result;
}

uint32_t dAudioAIDLImpl::GetAudioIntelligentEqualizerMode(int32_t handle, int32_t& mode)
{
    android::sp<Dap> dap;
    auto result = GetDap(handle, &DapCaps::supportsIntelligentEqualizerMode, dap);
    Mixer::DolbyMs12_2_6_IeqMode value;
    if (result == WPEFramework::Core::ERROR_NONE) {
        result = Result(dap->getIntelligentEqualizerMode(&value), __func__);
        if (result == WPEFramework::Core::ERROR_NONE) mode = static_cast<int32_t>(value);
    }
    return result;
}

uint32_t dAudioAIDLImpl::SetAudioGraphicEqualizerMode(int32_t handle, int32_t mode)
{
    if (mode < 0 || mode > 3) return Invalid(__func__);
    android::sp<Dap> dap;
    auto result = GetDap(handle, &DapCaps::supportsGraphicEqualizerMode, dap);
    return result == WPEFramework::Core::ERROR_NONE
        ? Result(dap->setGraphicEqualizerMode(static_cast<Mixer::DolbyMs12_2_6_GeqMode>(mode)), __func__) : result;
}

uint32_t dAudioAIDLImpl::GetAudioGraphicEqualizerMode(int32_t handle, int32_t& mode)
{
    android::sp<Dap> dap;
    auto result = GetDap(handle, &DapCaps::supportsGraphicEqualizerMode, dap);
    Mixer::DolbyMs12_2_6_GeqMode value;
    if (result == WPEFramework::Core::ERROR_NONE) {
        result = Result(dap->getGraphicEqualizerMode(&value), __func__);
        if (result == WPEFramework::Core::ERROR_NONE) mode = static_cast<int32_t>(value);
    }
    return result;
}

uint32_t dAudioAIDLImpl::SetAudioDRCMode(int32_t handle, int32_t mode)
{
    if (mode < 0 || mode > 1) return Invalid(__func__);
    android::sp<Dap> dap;
    auto result = GetDap(handle, &DapCaps::supportsDynamicRangeControlMode, dap);
    return result == WPEFramework::Core::ERROR_NONE
        ? Result(dap->setDynamicRangeControlMode(static_cast<Mixer::DolbyMs12_2_6_DrcMode>(mode)), __func__) : result;
}

uint32_t dAudioAIDLImpl::GetAudioDRCMode(int32_t handle, int32_t& mode)
{
    android::sp<Dap> dap;
    auto result = GetDap(handle, &DapCaps::supportsDynamicRangeControlMode, dap);
    Mixer::DolbyMs12_2_6_DrcMode value;
    if (result == WPEFramework::Core::ERROR_NONE) {
        result = Result(dap->getDynamicRangeControlMode(&value), __func__);
        if (result == WPEFramework::Core::ERROR_NONE) mode = static_cast<int32_t>(value);
    }
    return result;
}

uint32_t dAudioAIDLImpl::SetAudioVolumeLeveller(int32_t handle, AudioInterface::VolumeLeveller settings)
{
    if (settings.mode > 2 || settings.level > 10) return Invalid(__func__);
    android::sp<Dap> dap;
    auto result = GetDap(handle, &DapCaps::supportsVolumeLeveller, dap);
    if (result == WPEFramework::Core::ERROR_NONE) {
        result = Result(dap->setVolumeLeveller(static_cast<Mixer::DolbyMs12_2_6_LevellerMode>(settings.mode), settings.level), __func__);
    }
    if (result == WPEFramework::Core::ERROR_NONE) result = Persist(ProfileProperty("VolumeLeveller.mode"), std::to_string(settings.mode));
    if (result == WPEFramework::Core::ERROR_NONE) result = Persist(ProfileProperty("VolumeLeveller.level"), std::to_string(settings.level));
    return result;
}

uint32_t dAudioAIDLImpl::GetAudioVolumeLeveller(int32_t handle, AudioInterface::VolumeLeveller& settings)
{
    android::sp<Dap> dap;
    auto result = GetDap(handle, &DapCaps::supportsVolumeLeveller, dap);
    Mixer::DolbyMs12_2_6_LevellerSettings value;
    if (result == WPEFramework::Core::ERROR_NONE) {
        result = Result(dap->getVolumeLeveller(&value), __func__);
        if (result == WPEFramework::Core::ERROR_NONE) {
            auto mode = static_cast<int32_t>(value.mode);
            if (mode < 0 || mode > 2 || value.level < 0 || value.level > 10) return Invalid(__func__);
            settings = { static_cast<uint8_t>(mode), static_cast<uint8_t>(value.level) };
        }
    }
    return result;
}

uint32_t dAudioAIDLImpl::SetAudioSurroudVirtualizer(int32_t handle, AudioInterface::SurroundVirtualizer settings)
{
    if (settings.mode > 2 || settings.boost > 96) return Invalid(__func__);
    android::sp<Dap> dap;
    auto result = GetDap(handle, &DapCaps::supportsSurroundVirtualizer, dap);
    if (result == WPEFramework::Core::ERROR_NONE) {
        result = Result(dap->setSurroundVirtualizer(static_cast<Mixer::DolbyMs12_2_6_VirtualizerMode>(settings.mode), settings.boost), __func__);
    }
    if (result == WPEFramework::Core::ERROR_NONE) result = Persist(ProfileProperty("SurroundVirtualizer.mode"), std::to_string(settings.mode));
    if (result == WPEFramework::Core::ERROR_NONE) result = Persist(ProfileProperty("SurroundVirtualizer.boost"), std::to_string(settings.boost));
    return result;
}

uint32_t dAudioAIDLImpl::GetAudioSurroudVirtualizer(int32_t handle, AudioInterface::SurroundVirtualizer& settings)
{
    android::sp<Dap> dap;
    auto result = GetDap(handle, &DapCaps::supportsSurroundVirtualizer, dap);
    Mixer::DolbyMs12_2_6_VirtualizerSettings value;
    if (result == WPEFramework::Core::ERROR_NONE) {
        result = Result(dap->getSurroundVirtualizer(&value), __func__);
        if (result == WPEFramework::Core::ERROR_NONE) {
            auto mode = static_cast<int32_t>(value.mode);
            if (mode < 0 || mode > 2 || value.boost < 0 || value.boost > 96) return Invalid(__func__);
            settings = { static_cast<uint8_t>(mode), static_cast<uint8_t>(value.boost) };
        }
    }
    return result;
}

uint32_t dAudioAIDLImpl::GetAudioMS12ProfileList(int32_t handle, AudioInterface::IDeviceSettingsAudioMS12AudioProfileIterator*& profiles) const
{
    profiles = nullptr;
    auto device = FindDevice(handle);
    if (!device) return WPEFramework::Core::ERROR_BAD_REQUEST;
    if (!device->caps.dolbyMs12AudioProfiles) {
        return Unsupported(handle, __func__, "MS12 profiles not advertised");
    }
    std::list<AudioInterface::MS12AudioProfile> list;
    for (const auto& profile : *device->caps.dolbyMs12AudioProfiles) {
        if (!profile) return Invalid("null MS12 profile");
        list.push_back({ android::String8(*profile).c_str() });
    }
    profiles = WPEFramework::Core::ServiceType<WPEFramework::RPC::IteratorType<
        AudioInterface::IDeviceSettingsAudioMS12AudioProfileIterator>>::Create<AudioInterface::IDeviceSettingsAudioMS12AudioProfileIterator>(list);
    if (profiles == nullptr) {
        DSLOG_ERR("Unable to allocate MS12 profile iterator");
        return WPEFramework::Core::ERROR_GENERAL;
    }
    return WPEFramework::Core::ERROR_NONE;
}

uint32_t dAudioAIDLImpl::GetAudioMS12Profile(int32_t handle, std::string& profile)
{
    PropertyValue value;
    auto result = ReadProperty(handle, Property::DOLBY_MS12_AUDIO_PROFILE, value);
    if (result != WPEFramework::Core::ERROR_NONE) return result;
    android::String16 name;
    result = Extract<Value::stringValue>(value, name);
    if (result == WPEFramework::Core::ERROR_NONE) profile = android::String8(name).c_str();
    return result;
}

uint32_t dAudioAIDLImpl::SetAudioMS12Profile(int32_t handle, const std::string& profile)
{
    auto device = FindDevice(handle);
    if (!device) return WPEFramework::Core::ERROR_BAD_REQUEST;
    if (profile.empty()) return Invalid(__func__);
    if (!device->caps.dolbyMs12AudioProfiles) return Unsupported(handle, __func__, "profiles not advertised");
    const android::String16 name(profile.c_str());
    if (std::none_of(device->caps.dolbyMs12AudioProfiles->begin(), device->caps.dolbyMs12AudioProfiles->end(),
            [&](const std::optional<android::String16>& item) { return item && *item == name; })) {
        return Invalid(__func__);
    }
    auto result = WriteProperty(handle, Property::DOLBY_MS12_AUDIO_PROFILE, MakeValue<Value::stringValue>(name));
    return result == WPEFramework::Core::ERROR_NONE ? Persist("audio.MS12Profile", profile) : result;
}

uint32_t dAudioAIDLImpl::Persist(const std::string& key, const std::string& value)
{
    std::lock_guard<std::recursive_mutex> guard(_persistenceLock);
    try {
        device::HostPersistence::getInstance().persistHostProperty(key, value);
    } catch (const std::exception& error) {
        DSLOG_ERR("Persisting %s failed: %s", key.c_str(), error.what());
        return WPEFramework::Core::ERROR_GENERAL;
    }
    return WPEFramework::Core::ERROR_NONE;
}

std::string dAudioAIDLImpl::ProfileProperty(const std::string& property) const
{
    std::lock_guard<std::recursive_mutex> guard(_persistenceLock);
    return "audio." + device::HostPersistence::getInstance().getProperty("audio.MS12Profile", "Off") + "." + property;
}

uint32_t dAudioAIDLImpl::GetAudioEnablePersist(int32_t handle, bool& enabled, std::string& portName)
{
    if (!FindDevice(handle)) return WPEFramework::Core::ERROR_BAD_REQUEST;
    if (portName.empty()) return Invalid(__func__);
    std::lock_guard<std::recursive_mutex> guard(_persistenceLock);
    const auto key = "audio." + portName + ".isEnabled";
    std::string defaultValue = "TRUE";
    try {
        defaultValue = device::HostPersistence::getInstance().getDefaultProperty(key);
    } catch (const std::invalid_argument&) {
        DSLOG_WARN("No default for %s; legacy policy enables ports by default", key.c_str());
    }
    auto value = device::HostPersistence::getInstance().getProperty(key, defaultValue);
    if (value != "TRUE" && value != "FALSE") return Invalid("persisted port enable");
    enabled = value == "TRUE";
    return WPEFramework::Core::ERROR_NONE;
}

uint32_t dAudioAIDLImpl::SetAudioEnablePersist(int32_t handle, bool enable, const std::string portName)
{
    if (!FindDevice(handle)) return WPEFramework::Core::ERROR_BAD_REQUEST;
    if (portName.empty()) return Invalid(__func__);
    return Persist("audio." + portName + ".isEnabled", enable ? "TRUE" : "FALSE");
}

uint32_t dAudioAIDLImpl::ReadDefault(int32_t handle, const std::string& property, int32_t& value)
{
    if (!FindDevice(handle)) return WPEFramework::Core::ERROR_BAD_REQUEST;
    std::lock_guard<std::recursive_mutex> guard(_persistenceLock);
    auto key = ProfileProperty(property);
    std::string text = "0";
    try {
        text = device::HostPersistence::getInstance().getDefaultProperty(key);
    } catch (const std::invalid_argument&) {
        DSLOG_WARN("No default for %s; using legacy RPC reset value 0", key.c_str());
    }
    try {
        size_t used = 0;
        auto parsed = std::stoi(text, &used);
        if (used != text.size()) return Invalid("audio reset default");
        value = parsed;
    } catch (const std::invalid_argument&) {
        return Invalid("audio reset default");
    } catch (const std::out_of_range&) {
        return Invalid("audio reset default");
    }
    return WPEFramework::Core::ERROR_NONE;
}

uint32_t dAudioAIDLImpl::ResetAudioDialogEnhancement(int32_t handle)
{
    int32_t value;
    auto result = ReadDefault(handle, "EnhancerLevel", value);
    return result == WPEFramework::Core::ERROR_NONE ? SetAudioDialogEnhancement(handle, value) : result;
}

uint32_t dAudioAIDLImpl::ResetAudioBassEnhancer(int32_t handle)
{
    int32_t value;
    auto result = ReadDefault(handle, "BassBoost", value);
    return result == WPEFramework::Core::ERROR_NONE ? SetAudioBassEnhancer(handle, value) : result;
}

uint32_t dAudioAIDLImpl::ResetAudioVolumeLeveller(int32_t handle)
{
    int32_t mode, level;
    auto result = ReadDefault(handle, "VolumeLeveller.mode", mode);
    if (result == WPEFramework::Core::ERROR_NONE) result = ReadDefault(handle, "VolumeLeveller.level", level);
    if (result != WPEFramework::Core::ERROR_NONE) return result;
    if (mode < 0 || mode > 2 || level < 0 || level > 10) return Invalid(__func__);
    return SetAudioVolumeLeveller(handle, { static_cast<uint8_t>(mode), static_cast<uint8_t>(level) });
}

uint32_t dAudioAIDLImpl::ResetAudioSurroundVirtualizer(int32_t handle)
{
    int32_t mode, boost;
    auto result = ReadDefault(handle, "SurroundVirtualizer.mode", mode);
    if (result == WPEFramework::Core::ERROR_NONE) result = ReadDefault(handle, "SurroundVirtualizer.boost", boost);
    if (result != WPEFramework::Core::ERROR_NONE) return result;
    if (mode < 0 || mode > 2 || boost < 0 || boost > 96) return Invalid(__func__);
    return SetAudioSurroudVirtualizer(handle, { static_cast<uint8_t>(mode), static_cast<uint8_t>(boost) });
}

uint32_t dAudioAIDLImpl::GetAudioHDMIARCPortId(int32_t handle, int32_t& portId)
{
    if (!FindDevice(handle)) return WPEFramework::Core::ERROR_BAD_REQUEST;
    std::lock_guard<std::recursive_mutex> guard(_persistenceLock);
    try {
        const auto text = device::HostPersistence::getInstance().getDefaultProperty("HDMIARC.port.Id");
        size_t used = 0;
        auto value = std::stoi(text, &used);
        if (used != text.size()) return Invalid(__func__);
        portId = value;
    } catch (const std::invalid_argument& error) {
        DSLOG_ERR("HDMIARC.port.Id unavailable or invalid: %s", error.what());
        return WPEFramework::Core::ERROR_UNAVAILABLE;
    } catch (const std::out_of_range&) {
        return Invalid(__func__);
    }
    return WPEFramework::Core::ERROR_NONE;
}

uint32_t dAudioAIDLImpl::GetSupportedCompressions(int32_t handle, IDeviceSettingsAudioCompressionIterator*& compressions)
{
    compressions = nullptr;
    return Unsupported(handle, __func__, "legacy compression levels have no confirmed AIDL mapping (#883)");
}
uint32_t dAudioAIDLImpl::GetAudioCompression(int32_t handle, AudioCompression&)
{ return Unsupported(handle, __func__, "compression is not DRC LINE/RF (#883)"); }
uint32_t dAudioAIDLImpl::SetAudioCompression(int32_t handle, AudioCompression)
{ return Unsupported(handle, __func__, "compression is not DRC LINE/RF (#883)"); }
uint32_t dAudioAIDLImpl::GetAudioCompression(int32_t handle, int32_t&)
{ return Unsupported(handle, __func__, "0-10 compression has no AIDL equivalent (#883)"); }
uint32_t dAudioAIDLImpl::SetAudioCompression(int32_t handle, int32_t)
{ return Unsupported(handle, __func__, "0-10 compression has no AIDL equivalent (#883)"); }
uint32_t dAudioAIDLImpl::SetAudioDolbyVolumeMode(int32_t handle, bool enable)
{
    android::sp<Dap> dap;
    auto result = GetDap(handle, &DapCaps::supportsVolumeModelerEnabled, dap);
    return result == WPEFramework::Core::ERROR_NONE ? Result(dap->setVolumeModelerEnabled(enable), __func__) : result;
}

uint32_t dAudioAIDLImpl::GetAudioDolbyVolumeMode(int32_t handle, bool& enabled)
{
    android::sp<Dap> dap;
    auto result = GetDap(handle, &DapCaps::supportsVolumeModelerEnabled, dap);
    return result == WPEFramework::Core::ERROR_NONE ? Result(dap->getVolumeModelerEnabled(&enabled), __func__) : result;
}

uint32_t dAudioAIDLImpl::GetAudioLEConfig(int32_t handle, bool&)
{ return Unsupported(handle, __func__, "LE is not post-gain (#839)"); }
uint32_t dAudioAIDLImpl::EnableAudioLEConfig(int32_t handle, bool)
{ return Unsupported(handle, __func__, "LE is not post-gain (#839)"); }
uint32_t dAudioAIDLImpl::GetAudioSinkDeviceAtmosCapability(int32_t handle, DolbyAtmosCapability& capability)
{
    bool advertised;
    bool supported;
    auto result = ReadAtmosSupport(handle, advertised, supported);
    if (result != WPEFramework::Core::ERROR_NONE) {
        return result;
    }
    if (!advertised) {
        return Unsupported(handle, __func__, "DOLBY_ATMOS_SUPPORT not advertised by output port");
    }
    // Lossy: AIDL reports a boolean, so AUDIO_DOLBY_ATMOS_DDPLUS_STREAM is never reported (#881).
    capability = supported ? AudioInterface::AUDIO_DOLBY_ATMOS_METADATA : AudioInterface::AUDIO_DOLBY_ATMOS_NOT_SUPPORTED;
    return WPEFramework::Core::ERROR_NONE;
}

uint32_t dAudioAIDLImpl::SetAudioAtmosOutputMode(int32_t handle, bool enable)
{
    if (!FindDevice(handle)) {
        return WPEFramework::Core::ERROR_BAD_REQUEST;
    }
    bool attempted = false;

    // Atmos lock on the port's MS12 DAP, when advertised.
    android::sp<Dap> dap;
    bool previousLock = false;
    bool lockApplied = false;
    if (HasMs12(handle)) {
        auto result = GetDap(handle, &DapCaps::supportsAtmosLock, dap);
        if (result == WPEFramework::Core::ERROR_NONE) {
            attempted = true;
            Result(dap->getAtmosLock(&previousLock), "getAtmosLock");
            result = Result(dap->setAtmosLock(enable), "setAtmosLock");
            if (result != WPEFramework::Core::ERROR_NONE) {
                return result;
            }
            lockApplied = true;
        } else if (result != WPEFramework::Core::ERROR_NOT_SUPPORTED) {
            return result;
        }
    }

    // On TVs, advertise or hide Atmos on the HDMI inputs' EDID.
    auto& policy = EdidPolicy::Instance();
    if (policy.HasWriter()) {
        attempted = true;
        const bool previous = policy.IsAtmosEnabled();
        policy.SetAtmosEnabled(enable);
        if (!policy.Reapply()) {
            DSLOG_ERR("%s: failed to apply HDMI input EDID, reverting", __func__);
            policy.SetAtmosEnabled(previous);
            policy.Reapply();
            if (lockApplied) {
                Result(dap->setAtmosLock(previousLock), "restore Atmos lock");
            }
            return WPEFramework::Core::ERROR_GENERAL;
        }
    }

    if (!attempted) {
        return Unsupported(handle, __func__, "no DAP Atmos lock and no HDMI input EDID owner");
    }
    DSLOG_INFO("%s: handle=%d enable=%d", __func__, handle, enable);
    return WPEFramework::Core::ERROR_NONE;
}

uint32_t dAudioAIDLImpl::SetSAD(int32_t handle, const uint8_t sadList[], uint8_t count)
{
    auto device = FindDevice(handle);
    if (!device) {
        return WPEFramework::Core::ERROR_BAD_REQUEST;
    }
    if (device->type != AudioPortType::AUDIO_PORT_TYPE_HDMIARC) {
        DSLOG_ERR("%s: handle=%d is not an HDMI ARC port", __func__, handle);
        return WPEFramework::Core::ERROR_BAD_REQUEST;
    }
    // sadList is the packed CTA-861 Short Audio Descriptors (3 bytes each).
    if ((count > 0 && sadList == nullptr) || (count % EdidPolicy::kSadSize) != 0 || count > EdidPolicy::kMaxDataBlockPayload) {
        return Invalid(__func__);
    }
    auto& policy = EdidPolicy::Instance();
    if (!policy.HasWriter()) {
        return Unsupported(handle, __func__, "no HDMI input EDID owner (non-TV or legacy HDMI input backend)");
    }
    bool hadOverride;
    std::vector<uint8_t> previous;
    policy.GetSadOverride(hadOverride, previous);
    std::vector<uint8_t> sads(sadList, sadList + count);
    if (!policy.SetSadOverride(sads)) {
        return Invalid(__func__);
    }
    if (!policy.Reapply()) {
        DSLOG_ERR("%s: failed to apply HDMI input EDID, reverting", __func__);
        policy.SetSadOverride(hadOverride ? previous : std::vector<uint8_t>());
        policy.Reapply();
        return WPEFramework::Core::ERROR_GENERAL;
    }
    DSLOG_INFO("%s: handle=%d applied %u SADs", __func__, handle, static_cast<unsigned>(count / EdidPolicy::kSadSize));
    return WPEFramework::Core::ERROR_NONE;
}

uint32_t dAudioAIDLImpl::GetSupportedARCTypes(int32_t handle, int32_t&)
{ return Unsupported(handle, __func__, "no equivalent ARC/eARC capability enumeration"); }
uint32_t dAudioAIDLImpl::IsAudioMSDecoded(int32_t handle, bool&)
{ return Unsupported(handle, __func__, "MS11 is deprecated"); }
uint32_t dAudioAIDLImpl::IsAudioMS12Decoded(int32_t handle, bool& decoded)
{
    if (!FindDevice(handle)) {
        return WPEFramework::Core::ERROR_BAD_REQUEST;
    }
    decoded = false;
    if (HasMs12(handle)) {
        for (auto codec : DecoderCodecs()) {
            switch (codec) {
            case Decoder::Codec::DOLBY_AC3:
            case Decoder::Codec::DOLBY_AC3_PLUS:
            case Decoder::Codec::DOLBY_AC3_PLUS_JOC:
            case Decoder::Codec::DOLBY_AC4:
            case Decoder::Codec::DOLBY_MAT:
            case Decoder::Codec::DOLBY_MAT2:
            case Decoder::Codec::DOLBY_TRUEHD:
                decoded = true;
                break;
            default:
                break;
            }
        }
    }
    return WPEFramework::Core::ERROR_NONE;
}
uint32_t dAudioAIDLImpl::SetAudioDelayOffset(int32_t handle, uint32_t)
{ return Unsupported(handle, __func__, "delay offset has no confirmed AIDL mapping"); }
uint32_t dAudioAIDLImpl::GetAudioDelayOffset(int32_t handle, uint32_t&)
{ return Unsupported(handle, __func__, "delay offset has no confirmed AIDL mapping"); }
uint32_t dAudioAIDLImpl::SetAudioGain(int32_t handle, float)
{ return Unsupported(handle, __func__, "REFERENCE_LEVEL requires playback sink resource ownership"); }
uint32_t dAudioAIDLImpl::GetAudioGain(int32_t handle, float&)
{ return Unsupported(handle, __func__, "REFERENCE_LEVEL requires playback sink resource selection"); }
uint32_t dAudioAIDLImpl::SetAssociatedAudioMixing(int32_t handle, bool)
{ return Unsupported(handle, __func__, "AC4 property requires the playback-owned decoder controller"); }
uint32_t dAudioAIDLImpl::GetAssociatedAudioMixing(int32_t handle, bool&)
{ return Unsupported(handle, __func__, "requires selection of the active playback decoder"); }
uint32_t dAudioAIDLImpl::SetAudioPrimaryLanguage(int32_t handle, const std::string&)
{ return Unsupported(handle, __func__, "AC4_PREFERRED_LANG1 requires the playback-owned decoder controller"); }
uint32_t dAudioAIDLImpl::GetAudioPrimaryLanguage(int32_t handle, std::string&)
{ return Unsupported(handle, __func__, "requires selection of the active playback decoder"); }
uint32_t dAudioAIDLImpl::SetAudioSecondaryLanguage(int32_t handle, const std::string&)
{ return Unsupported(handle, __func__, "AC4_PREFERRED_LANG2 requires the playback-owned decoder controller"); }
uint32_t dAudioAIDLImpl::GetAudioSecondaryLanguage(int32_t handle, std::string&)
{ return Unsupported(handle, __func__, "requires selection of the active playback decoder"); }
uint32_t dAudioAIDLImpl::SetAudioFaderControl(int32_t handle, int32_t)
{ return Unsupported(handle, __func__, "requires the playback-owned mixer controller"); }
uint32_t dAudioAIDLImpl::SetAudioMixerLevels(int32_t handle, AudioInterface::AudioInput, int32_t)
{ return Unsupported(handle, __func__, "requires playback mixer controller and input-routing policy"); }
uint32_t dAudioAIDLImpl::SetAudioMS12SettingsOverride(int32_t handle, const std::string, const std::string, const std::string, const std::string)
{ return Unsupported(handle, __func__, "profile override schema is middleware-owned, not an AIDL property"); }
