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
#pragma once

#include "dAudio.h"

#ifdef LOG_PRI
#undef LOG_PRI
#endif

#include <com/rdk/hal/audiomixer/IAudioMixer.h>
#include <com/rdk/hal/audiomixer/IAudioMixerManager.h>
#include <com/rdk/hal/audiomixer/IAudioOutputPort.h>
#include <com/rdk/hal/audiomixer/IAudioOutputPortController.h>
#include <com/rdk/hal/audiomixer/IDolbyMs12_2_6_Dap.h>
#include <com/rdk/hal/audiodecoder/IAudioDecoderManager.h>
#include <com/rdk/hal/audiosink/IAudioSinkManager.h>
#include <memory>
#include <mutex>
#include <vector>

class dAudioAIDLImpl : public hal::dAudio::IPlatform {
public:
    dAudioAIDLImpl();
    explicit dAudioAIDLImpl(android::sp<com::rdk::hal::audiomixer::IAudioMixerManager> manager);
    dAudioAIDLImpl(android::sp<com::rdk::hal::audiomixer::IAudioMixerManager> manager,
        android::sp<com::rdk::hal::audiodecoder::IAudioDecoderManager> decoderManager,
        android::sp<com::rdk::hal::audiosink::IAudioSinkManager> sinkManager);
    ~dAudioAIDLImpl() override;
    dAudioAIDLImpl(const dAudioAIDLImpl&) = delete;
    dAudioAIDLImpl& operator=(const dAudioAIDLImpl&) = delete;

    void InitialiseHAL() override;
    void setAllCallbacks(const CallbackBundle bundle) override;
    void getPersistenceValue() override;

    uint32_t GetAudioPort(AudioPortType type, int32_t index, int32_t& handle) override;
    uint32_t GetAudioCapabilities(int32_t handle, int32_t& capabilities) override;
    uint32_t GetAudioMS12Capabilities(int32_t handle, int32_t& capabilities) override;
    uint32_t GetAudioFormat(int32_t handle, AudioFormat& format) override;
    uint32_t GetAudioEncoding(int32_t handle, AudioEncoding& encoding) override;
    uint32_t GetSupportedCompressions(int32_t handle, IDeviceSettingsAudioCompressionIterator*& compressions) override;
    uint32_t GetAudioCompression(int32_t handle, AudioCompression& compression) override;
    uint32_t SetAudioCompression(int32_t handle, AudioCompression compression) override;
    uint32_t GetAudioCompression(int32_t handle, int32_t& compression) override;
    uint32_t SetAudioCompression(int32_t handle, int32_t compression) override;
    uint32_t SetAudioLevel(int32_t handle, float level) override;
    uint32_t GetAudioLevel(int32_t handle, float& level) override;
    uint32_t SetAudioGain(int32_t handle, float gain) override;
    uint32_t GetAudioGain(int32_t handle, float& gain) override;
    uint32_t SetAudioMute(int32_t handle, bool mute) override;
    uint32_t IsAudioMuted(int32_t handle, bool& muted) override;
    uint32_t SetAudioDucking(int32_t handle, AudioDuckingType type, AudioDuckingAction action, uint8_t level) override;
    uint32_t GetStereoMode(int32_t handle, AudioStereoMode& mode, bool persist) override;
    uint32_t SetStereoMode(int32_t handle, AudioStereoMode mode, bool persist) override;
    uint32_t GetStereoAuto(int32_t handle, int32_t& mode) override;
    uint32_t SetStereoAuto(int32_t handle, int32_t mode, bool persist) override;
    uint32_t SetAssociatedAudioMixing(int32_t handle, bool mixing) override;
    uint32_t GetAssociatedAudioMixing(int32_t handle, bool& mixing) override;
    uint32_t SetAudioFaderControl(int32_t handle, int32_t balance) override;
    uint32_t GetAudioFaderControl(int32_t handle, int32_t& balance) override;
    uint32_t SetAudioPrimaryLanguage(int32_t handle, const std::string& language) override;
    uint32_t GetAudioPrimaryLanguage(int32_t handle, std::string& language) override;
    uint32_t SetAudioSecondaryLanguage(int32_t handle, const std::string& language) override;
    uint32_t GetAudioSecondaryLanguage(int32_t handle, std::string& language) override;
    uint32_t IsAudioOutputConnected(int32_t handle, bool& connected) override;
    uint32_t GetAudioSinkDeviceAtmosCapability(int32_t handle, DolbyAtmosCapability& capability) override;
    uint32_t SetAudioAtmosOutputMode(int32_t handle, bool enable) override;
    uint32_t IsAudioPortEnabled(int32_t handle, bool& enabled) override;
    uint32_t EnableAudioPort(int32_t handle, bool enable) override;
    uint32_t GetSupportedARCTypes(int32_t handle, int32_t& types) override;
    uint32_t SetSAD(int32_t handle, const uint8_t sadList[], uint8_t count) override;
    uint32_t EnableARC(int32_t handle, IDeviceSettingsAudio::AudioARCStatus status) override;
    uint32_t GetAudioEnablePersist(int32_t handle, bool& enabled, std::string& portName) override;
    uint32_t SetAudioEnablePersist(int32_t handle, bool enable, const std::string portName) override;
    uint32_t IsAudioMSDecoded(int32_t handle, bool& decoded) override;
    uint32_t IsAudioMS12Decoded(int32_t handle, bool& decoded) override;
    uint32_t GetAudioLEConfig(int32_t handle, bool& enabled) override;
    uint32_t EnableAudioLEConfig(int32_t handle, bool enable) override;
    uint32_t SetAudioDelay(int32_t handle, uint32_t delay) override;
    uint32_t GetAudioDelay(int32_t handle, uint32_t& delay) override;
    uint32_t SetAudioDelayOffset(int32_t handle, uint32_t offset) override;
    uint32_t GetAudioDelayOffset(int32_t handle, uint32_t& offset) override;
    uint32_t SetAudioDialogEnhancement(int32_t handle, int32_t level) override;
    uint32_t GetAudioDialogEnhancement(int32_t handle, int32_t& level) override;
    uint32_t SetAudioDolbyVolumeMode(int32_t handle, bool enable) override;
    uint32_t GetAudioDolbyVolumeMode(int32_t handle, bool& enabled) override;
    uint32_t SetAudioIntelligentEqualizerMode(int32_t handle, int32_t mode) override;
    uint32_t GetAudioIntelligentEqualizerMode(int32_t handle, int32_t& mode) override;
    uint32_t SetAudioVolumeLeveller(int32_t handle, IDeviceSettingsAudio::VolumeLeveller settings) override;
    uint32_t GetAudioVolumeLeveller(int32_t handle, IDeviceSettingsAudio::VolumeLeveller& settings) override;
    uint32_t SetAudioBassEnhancer(int32_t handle, int32_t boost) override;
    uint32_t GetAudioBassEnhancer(int32_t handle, int32_t& boost) override;
    uint32_t EnableAudioSurroudDecoder(int32_t handle, bool enable) override;
    uint32_t IsAudioSurroudDecoderEnabled(int32_t handle, bool& enabled) override;
    uint32_t SetAudioDRCMode(int32_t handle, int32_t mode) override;
    uint32_t GetAudioDRCMode(int32_t handle, int32_t& mode) override;
    uint32_t SetAudioSurroudVirtualizer(int32_t handle, IDeviceSettingsAudio::SurroundVirtualizer settings) override;
    uint32_t GetAudioSurroudVirtualizer(int32_t handle, IDeviceSettingsAudio::SurroundVirtualizer& settings) override;
    uint32_t SetAudioMISteering(int32_t handle, bool enable) override;
    uint32_t GetAudioMISteering(int32_t handle, bool& enabled) override;
    uint32_t SetAudioGraphicEqualizerMode(int32_t handle, int32_t mode) override;
    uint32_t GetAudioGraphicEqualizerMode(int32_t handle, int32_t& mode) override;
    uint32_t GetAudioMS12ProfileList(int32_t handle, IDeviceSettingsAudio::IDeviceSettingsAudioMS12AudioProfileIterator*& profiles) const override;
    uint32_t GetAudioMS12Profile(int32_t handle, std::string& profile) override;
    uint32_t SetAudioMS12Profile(int32_t handle, const std::string& profile) override;
    uint32_t SetAudioMixerLevels(int32_t handle, IDeviceSettingsAudio::AudioInput input, int32_t volume) override;
    uint32_t SetAudioMS12SettingsOverride(int32_t handle, const std::string profileName, const std::string settingsName, const std::string value, const std::string state) override;
    uint32_t ResetAudioDialogEnhancement(int32_t handle) override;
    uint32_t ResetAudioBassEnhancer(int32_t handle) override;
    uint32_t ResetAudioSurroundVirtualizer(int32_t handle) override;
    uint32_t ResetAudioVolumeLeveller(int32_t handle) override;
    uint32_t GetAudioHDMIARCPortId(int32_t handle, int32_t& portId) override;

private:
    struct Device;
    struct Events;
    class PortListener;
    class ControllerListener;
    std::shared_ptr<Device> FindDevice(int32_t handle) const;
    uint32_t ReadProperty(int32_t handle, com::rdk::hal::audiomixer::OutputPortProperty property, com::rdk::hal::PropertyValue& value) const;
    uint32_t WriteProperty(int32_t handle, com::rdk::hal::audiomixer::OutputPortProperty property, const com::rdk::hal::PropertyValue& value);
    uint32_t GetDap(int32_t handle, bool com::rdk::hal::audiomixer::DolbyMs12_2_6_DapCapabilities::* support,
        android::sp<com::rdk::hal::audiomixer::IDolbyMs12_2_6_Dap>& dap);
    uint32_t OpenController(const std::shared_ptr<Device>& device);
    uint32_t Unsupported(int32_t handle, const char* operation, const char* reason) const;
    uint32_t ReadDefault(int32_t handle, const std::string& property, int32_t& value);
    uint32_t Persist(const std::string& key, const std::string& value);
    std::string ProfileProperty(const std::string& property) const;
    uint32_t ReadAtmosSupport(int32_t handle, bool& advertised, bool& supported) const;
    std::vector<com::rdk::hal::audiodecoder::Codec> DecoderCodecs() const;
    bool SinkSupportsAtmos() const;
    bool HasMs12(int32_t handle) const;

    mutable std::mutex _adminLock;
    std::mutex _initLock;
    mutable std::recursive_mutex _persistenceLock;
    android::sp<com::rdk::hal::audiomixer::IAudioMixerManager> _manager;
    android::sp<com::rdk::hal::audiodecoder::IAudioDecoderManager> _decoderManager;
    android::sp<com::rdk::hal::audiosink::IAudioSinkManager> _sinkManager;
    std::vector<std::shared_ptr<Device>> _devices;
    std::shared_ptr<Events> _events;
    bool _initialized;
};
