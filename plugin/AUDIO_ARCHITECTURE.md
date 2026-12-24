# DS-Audio Architecture

## Purpose

DS-Audio is a DeviceSettings component that exposes audio output configuration, capabilities, and notifications through `Exchange::IDeviceSettingsAudio`. It is aggregated by the DeviceSettings Thunder plugin rather than deployed as an independent plugin.

The component supports two hardware backends:

- **AIDL HAL:** Uses the Polaris Audio Mixer service, physical audio output ports, and the typed Dolby MS12 2.6 DAP interface.
- **Legacy DS HAL:** Uses `dsAudio*` and related DS HAL APIs.

When Audio AIDL support is compiled and `IAudioMixerManager` is published, `Audio::Create()` constructs `dAudioAIDLImpl`; otherwise it constructs `dAudioImpl`. The selected AIDL backend controls physical outputs, not player-owned sink or decoder sessions.

This document describes the current implementation, including unsupported mappings and the initialization integration limitation described below.

## System Architecture

```mermaid
flowchart TB
    Client[Client application]
    Thunder[Thunder Core]
    Audio_Service[Audio Service]

    subgraph RDKV[Legacy RDK-V HAL]
        DSHAL[dsAudio APIs]
    end

    subgraph Plugin[DeviceSettings plugin process]
        DS[DeviceSettings/Audio]
        Factory{isAIDLServiceAvailable?}
        Legacy[dAudioImpl]
        AIDL[dAudioAIDLImpl]
    end

    subgraph Persistence[Host Persistence]
        Persist[HostPersistence]
    end

    subgraph Polaris[Polaris AIDL services]
        AudioOut[IAudioOutput]
        AudioSink[IAudioSink]
        AudioMixer[IAudioMixer]
        AudioDecoder[IAudioDecoder]
        DolbyDAP[IDolbyMs12_2_6_Dap]
    end

    Client <-->|COM-RPC / generated JSON-RPC| Thunder
    Thunder <--> Audio_Service
    Audio_Service <--> DS
    DS <--> Factory
    Factory -->|no| Legacy
    Factory -->|yes| AIDL
    Legacy <--> RDKV
    AIDL <--> Persistence
    Legacy <--> Persistence
    AIDL <--> Polaris
```

The upstream Audio service is a consumer boundary, not a component implemented here. DS-Audio exposes COM-RPC interfaces; it does not itself register generated Audio JSON-RPC methods.

## Component Responsibilities

| Component | Responsibility |
| --- | --- |
| [`DeviceSettings`](DeviceSettings.h) | Manages Thunder lifecycle and aggregates `IDeviceSettingsAudio` for external COM-RPC access. |
| [`DeviceSettingsImp`](DeviceSettingsImplementation.h) | Implements the Exchange audio contract and delegates operations and notification registrations to `_audioSettings`. |
| [`DeviceSettingsAudioImpl`](DeviceSettingsAudioImplementation.h) | Owns the `Audio` facade, maintains registered notification clients, and dispatches audio events. |
| [`Audio`](Audio.h) | Selects the backend, installs the callback bundle, forwards operations, and converts backend callbacks into component notifications. |
| [`hal::dAudio::IPlatform`](hal/dAudio.h) | Defines the common initialization, callback, audio control, capability, and persistence contract. |
| [`dAudioAIDLImpl`](hal/dAudioAIDLImpl.h) | Maps supported operations to physical output-port properties, mixer reads, and typed DAP controls. |
| [`dAudioImpl`](hal/dAudioImpl.h) | Converts Exchange types to legacy DS HAL types and implements legacy settings restoration, controls, and callbacks. |
| [`HalFactoryUtility`](HalFactoryUtility.cpp) | Checks Binder service availability and caches the backend decision by service name. |
| [`device::HostPersistence`](DeviceSettingsTypes.h) | Loads user/default settings and stores explicitly persisted audio values. |

## Public Operations

The table describes backend behavior after successful initialization. Legacy availability remains dependent on the platform HAL and optional exported symbols.

| Exchange operation | Facade operation | AIDL mapping | Legacy mapping |
| --- | --- | --- | --- |
| Get audio port handle | `GetAudioPort(type, index)` | Adapter-local lookup after mixer/output-port enumeration | `dsGetAudioPort()` |
| Get audio capabilities | `GetAudioCapabilities()` | Output formats, `IAudioDecoder::getCapabilities().supportedCodecs` (AC3, AC3+, AC3+ JOC), `IAudioSinkManager::getPlatformCapabilities().supportsDolbyAtmos`, advertised AQ processors, and optional `DOLBY_ATMOS_SUPPORT` | `dsGetAudioCapabilities()` |
| Get MS12 control capabilities | `GetAudioMS12Capabilities()` | `IDolbyMs12_2_6_Dap::getCapabilities()`; `supportsVolumeModelerEnabled` reports `DOLBYVOLUME` | `dsGetMS12Capabilities()` |
| Query MS12 decode | `IsAudioMS12Decoded()` | Port advertises `DOLBY_MS12_2_6` and an audio decoder supports a Dolby codec | `dsIsAudioMS12Decode()` |
| Set/get Dolby Volume | `SetAudioDolbyVolumeMode()` / `GetAudioDolbyVolumeMode()` | `IDolbyMs12_2_6_Dap::set/getVolumeModelerEnabled()`, gated by `supportsVolumeModelerEnabled` | `dsSetDolbyVolumeMode()` / `dsGetDolbyVolumeMode()` |
| Get sink Atmos capability | `GetAudioSinkDeviceAtmosCapability()` | Output-port `DOLBY_ATMOS_SUPPORT`: true -> `AUDIO_DOLBY_ATMOS_METADATA`, false -> `AUDIO_DOLBY_ATMOS_NOT_SUPPORTED` (DD+ stream tier is not representable) | `dsGetSinkDeviceAtmosCapability()` |
| Set Atmos output mode | `SetAudioAtmosOutputMode()` | `IDolbyMs12_2_6_Dap::setAtmosLock()` when `supportsAtmosLock`, plus HDMI-input EDID policy (Atmos bit of E-AC-3/MAT SADs) when an EDID owner is registered | `dsSetAudioAtmosOutputMode()` |
| Set SAD list | `SetSAD()` | HDMI ARC handles only; packed 3-byte CTA-861 SADs (at most 10) replace the Audio Data Block of the HDMI-input EDID | `dsAudioSetSAD()` |
| Get current content format | `GetAudioFormat()` | `IAudioMixer::getCurrentSourceCodecs()` | `dsGetAudioFormat()` |
| Get output encoding | `GetAudioEncoding()` | `OUTPUT_FORMAT` mapped to PCM, AC3, or EAC3 where representable | Legacy stereo-mode/encoding conversion |
| Set/get volume | `SetAudioLevel()` / `GetAudioLevel()` | Output-port `VOLUME`, integer 0-100; fractional writes rounded | `dsSetAudioLevel()` / `dsGetAudioLevel()` |
| Set/get mute | `SetAudioMute()` / `IsAudioMuted()` | Output-port boolean `MUTE` | `dsSetAudioMute()` / `dsIsAudioMute()` |
| Set ducking | `SetAudioDucking()` | Middleware state plus per-port volume writes | Legacy middleware ducking and volume control |
| Set/get stereo mode and auto | `Set/GetStereoMode()`, `Set/GetStereoAuto()` | `OUTPUT_FORMAT`; persisted manual mode restored when leaving AUTO | `dsSet/GetStereoMode()` and legacy auto-mode policy |
| Set/get audio delay | `SetAudioDelay()` / `GetAudioDelay()` | Per-output `DELAY_MS`, not latency or queue depth | `dsSetAudioDelay()` / `dsGetAudioDelay()` with persistence policy |
| Enable/query output | `EnableAudioPort()` / `IsAudioPortEnabled()` | Output-port boolean `ENABLED` | `dsEnableAudioPort()` / `dsIsAudioPortEnabled()` |
| Query physical connection | `IsAudioOutputConnected()` | Output-port `CONNECTION_STATE` | `dsAudioOutIsConnected()` |
| Enable ARC/eARC output | `EnableARC()` | `ENABLED` on an ARC/eARC port matching the requested transport | `dsAudioEnableARC()` |
| Read fader balance | `GetAudioFaderControl()` | `IAudioMixer::getProperty(FADER_LEVEL)` | `dsGetFaderControl()` |
| Set/get confirmed MS12 processing controls | Dialog, bass, equalizer, leveller, surround, DRC, and MI methods | Typed DAP getters/setters, gated by advertised feature flags | Corresponding `dsSet/Get*` processing APIs |
| List/set/get MS12 profile | `GetAudioMS12ProfileList()`, `Set/GetAudioMS12Profile()` | Capability profile list and `DOLBY_MS12_AUDIO_PROFILE` property | `dsGetMS12AudioProfileList()`, `dsSet/GetMS12AudioProfile()` |
| Reset dialog/bass/virtualizer/leveller | `ResetAudio*()` | Read profile defaults and invoke the corresponding typed setter | Legacy default-setting and persistence policy |
| Persist port-enable preference | `Set/GetAudioEnablePersist()` | `HostPersistence`; separate from the hardware `ENABLED` property | `HostPersistence` |
| Get HDMI ARC port ID | `GetAudioHDMIARCPortId()` | Default property `HDMIARC.port.Id` | Legacy default-property lookup |

### AIDL Resource And Format Rules

- Enumeration follows `getAudioMixerIds()` -> `getAudioMixer()` -> `getAudioOutputPortIds()` -> `getAudioOutputPort()` -> `getCapabilities()`.
- AIDL output IDs are mixer-local. DS-Audio allocates positive instance-local handles and assigns zero-based indices per legacy port type across the enumerated mixers.
- HDMI, SPDIF/optical, speakers, ARC/eARC, and composite map to legacy port types. Unmapped types, including types without a legacy counterpart, are skipped.
- Reads normally require only the read-side output object. Property writes and even DAP getters require an exclusive output-port controller.
- The adapter intentionally uses physical-port `VOLUME`, `MUTE`, and `ENABLED`, rather than the mapping workbook's sink-session volume and start/stop operations. It does not open, start, stop, or close playback sink, mixer, or decoder sessions.
- Stereo mappings are `STEREO` -> `PCM_STEREO`, `SURROUND` -> `PCM_MULTICHANNEL`, `PASSTHROUGH` -> `PASSTHROUGH`, `DD` -> `AC3`, and `DDPLUS` -> `EAC3`. AUTO is queried separately.
- An empty current-codec list produces `AUDIO_FORMAT_NONE`; different simultaneous codecs cannot be represented by one legacy format and return unsupported.
- EAC3 JOC maps to EAC3 Atmos. TrueHD, MAT/MAT2, and AC4 codecs alone do not prove active Atmos metadata and are not promoted to Atmos variants.
- Capability bits combine output-port formats with decoder and sink platform capabilities. The decoder and sink managers are optional; when unavailable, only output-port information is reported.

### HDMI-Input EDID Audio Policy

`SetAudioAtmosOutputMode()` and `SetSAD()` change the EDID advertised on the TV's HDMI inputs. AIDL allows only one controller per HDMI input, and `dHdmiInAIDLImpl` already owns them, so DS-Audio does not open HDMI-input controllers itself.

- `hal/utils/HdmiInEdidAudioPolicy.h` holds the runtime policy: an Atmos-enabled flag and an optional SAD override. The policy is not persisted, matching the legacy behavior.
- `dHdmiInAIDLImpl` registers itself as the EDID writer after initialization and unregisters during teardown. Every EDID write, including `SetHDMIEdidVersion()`, fetches `getDefaultEDID()`, applies the policy, and calls `IHDMIInputController::setEDID()`.
- The policy edits each CTA-861 extension block: it replaces or inserts the Audio Data Block for a SAD override, rebuilding the data-block collection and preserving DTDs; when Atmos is disabled it clears byte 3 bit 0 of E-AC-3 (code 10) and MAT (code 12) SADs. It then recomputes the block checksum.
- If no EDID owner is registered (non-TV profile or legacy HDMI-input backend), `SetSAD()` returns `Core::ERROR_NOT_SUPPORTED`. `SetAudioAtmosOutputMode()` returns it only when neither the EDID path nor the DAP Atmos lock is available.
- If an EDID write fails, the previous policy and Atmos lock are restored and `Core::ERROR_GENERAL` is returned.

### Unsupported AIDL Operations

These entry points return `Core::ERROR_NOT_SUPPORTED`; the adapter does not fall back to legacy calls for individual operations.

| Operation group | Current limitation |
| --- | --- |
| Compression enums, compression levels 0-10, and supported compression enumeration | No confirmed equivalent; DRC LINE/RF is a different control. |
| LE configuration | Post-gain is not a confirmed LE equivalent (#839). |
| Gain | Playback sink selection/coordination is not implemented. |
| Associated audio mixing and primary/secondary languages | Active playback decoder selection and its write controller are not supplied to this adapter. |
| Fader writes and mixer-input levels | Playback mixer controller ownership and input-routing policy are not implemented. |
| Supported ARC types | No direct legacy ARC/eARC capability-enumeration equivalent is implemented. |
| MS11 decode identification | MS11 is deprecated. |
| Delay offsets | No confirmed separate AIDL offset mapping. |
| MONO/UNKNOWN stereo modes | No confirmed output-format mapping; AUTO also has no single legacy stereo-mode readback. |
| Arbitrary MS12 settings overrides | Middleware profile-override schema is not implemented as an AIDL property. |

## Event Mapping

| Exchange notification | AIDL source | Legacy source |
| --- | --- | --- |
| `OnAudioOutHotPlug` | `IAudioOutputPortListener::onPropertyChanged(CONNECTION_STATE)` for settled connected/disconnected values | `dsAudioOutRegisterConnectCB()` callback |
| `OnAudioFormatUpdate` | `IAudioMixerEventListener::onInputCodecChanged()` with codec conversion | `dsAudioFormatUpdateRegisterCB()` callback |
| `OnDolbyAtmosCapabilitiesChanged` | Output-port `DOLBY_ATMOS_SUPPORT` change, reported as `AUDIO_DOLBY_ATMOS_METADATA`/`AUDIO_DOLBY_ATMOS_NOT_SUPPORTED` with the boolean status | `dsAudioAtmosCapsChangeRegisterCB()` callback |
| `OnAudioPortStateChanged` | Successful adapter initialization reports `AUDIO_PORT_STATE_INITIALIZED` | Legacy initialization notification helper |
| `OnAudioLevelChanged` | Output-port `VOLUME` property change | Legacy volume-setting notification helper |
| `OnAudioModeEvent` | Representable `OUTPUT_FORMAT` property change, through `Audio::OnAudioModeChanged()` | Legacy stereo-mode notification helper |
| `OnAssociatedAudioMixingChanged` | Not emitted by the current AIDL adapter | Legacy associated-mixing notification helper |
| `OnAudioFaderControlChanged` | Not emitted by the current AIDL adapter | Legacy fader-setting notification helper |
| `OnAudioPrimaryLanguageChanged` / `OnAudioSecondaryLanguageChanged` | Not emitted by the current AIDL adapter | Legacy language-setting notification helpers |

Output-controller state callbacks and mixer lifecycle callbacks do not represent physical hotplug. Mixer error callbacks are logged rather than converted to an Exchange audio event.

## Class Diagram

```mermaid
classDiagram
    class DeviceSettings {
        -IDeviceSettingsAudio* _mDeviceSettingsAudio
        +Initialize(IShell*) string
        +Deinitialize(IShell*) void
    }

    class IDeviceSettingsAudio {
        <<Exchange interface>>
        +Register(clientName, notification) hresult
        +Unregister(notification) hresult
        +GetAudioPort(type, index, handle) hresult
        +SetAudioLevel(handle, level) hresult
        +SetStereoMode(handle, mode, persist) hresult
        +GetAudioCapabilities(handle, capabilities) hresult
    }

    class DeviceSettingsImp {
        -DeviceSettingsAudioImpl* _audioSettings
        +Configure(IShell*) hresult
    }

    class DeviceSettingsAudioImpl {
        -Audio _audio
        -notificationList _AudioNotifications
        -CriticalSection _callbackLock
        +Register(clientName, notification) hresult
        +Unregister(notification) hresult
        +InitialiseHAL() void
        +dispatchAudioEvent() void
    }

    class Audio {
        -shared_ptr~IPlatform~ _platform
        -INotification& _parent
        +Create(parent)$ Audio
        +Platform_init() void
        +InitialiseHAL() void
        +GetAudioPort(type, index, handle) uint32
        +SetAudioLevel(handle, level) uint32
        +SetStereoMode(handle, mode, persist) uint32
    }

    class AudioNotification {
        <<Audio::INotification>>
        +OnAudioOutHotPlug(type, index, connected) void
        +OnAudioFormatUpdate(format) void
        +OnAudioLevelChanged(level) void
        +OnAudioModeEvent(type, mode) void
    }

    class IPlatform {
        <<hal::dAudio::IPlatform>>
        +InitialiseHAL()* void
        +setAllCallbacks(bundle)* void
        +getPersistenceValue()* void
        +GetAudioPort(type, index, handle)* uint32
        +SetAudioLevel(handle, level)* uint32
        +SetAudioDRCMode(handle, mode)* uint32
    }

    class dAudioAIDLImpl {
        -vector~shared_ptr~ _devices
        -shared_ptr~Events~ _events
        -bool _initialized
        +InitialiseHAL() void
        -FindDevice(handle) shared_ptr
        -ReadProperty(handle, property, value) uint32
        -WriteProperty(handle, property, value) uint32
        -OpenController(device) uint32
        -GetDap(handle, support, dap) uint32
    }

    class Device {
        int32 handle
        AudioPortType type
        int32 index
        shared_ptr~MixerRegistration~ mixer
        sp~IAudioOutputPort~ port
        sp~IAudioOutputPortController~ controller
        OutputPortCapabilities caps
        bool ducking
        float requestedVolume
    }

    class MixerRegistration {
        sp~IAudioMixer~ mixer
        sp~MixerListener~ listener
        bool registered
    }

    class PortListener {
        +onPropertyChanged(property, value) Status
    }

    class MixerListener {
        +onInputCodecChanged(index, codec, contentType) Status
        +onStateChanged(oldState, newState) Status
        +onError(code, message) Status
    }

    class ControllerListener {
        +onStateChanged(oldState, newState) Status
    }

    class dAudioImpl {
        -bool _isInitialized
        +InitialiseHAL() void
        -registerHALCallbacks() dsError
        -initializeAudioSettings() void
        -audioConfigInit() void
        -resolve(library, symbol)$ void*
    }

    DeviceSettings o-- IDeviceSettingsAudio : aggregates
    DeviceSettingsImp ..|> IDeviceSettingsAudio
    DeviceSettingsImp *-- DeviceSettingsAudioImpl
    DeviceSettingsAudioImpl *-- Audio
    DeviceSettingsAudioImpl ..|> AudioNotification
    Audio --> AudioNotification : callback bundle
    Audio o-- IPlatform
    dAudioAIDLImpl ..|> IPlatform
    dAudioImpl ..|> IPlatform
    dAudioAIDLImpl *-- Device
    Device o-- MixerRegistration
    Device o-- PortListener
    Device o-- ControllerListener
    MixerRegistration o-- MixerListener
```

The diagram lists representative operations rather than every member of the audio contract. Adapter teardown is destructor-driven; `IPlatform` does not define a separate audio `DeInitialiseHAL()` operation.

## Initialization And Backend Selection

**Current integration limitation:** The legacy adapter calls `InitialiseHAL()` in its constructor, but the AIDL adapter constructor only initializes local state. `Audio::Platform_init()` installs callbacks and loads persistence; it does not call `InitialiseHAL()`. `DeviceSettingsImp::Configure()` also makes no separate audio initialization call. Consequently, the default AIDL construction path does not currently enumerate devices. The explicit `DeviceSettingsAudioImpl::InitialiseHAL()` -> `Audio::InitialiseHAL()` entry point must be invoked for that sequence to run.

```mermaid
sequenceDiagram
    participant DS as DeviceSettingsImp
    participant Component as DeviceSettingsAudioImpl
    participant Factory as Audio::Create
    participant SM as Binder ServiceManager
    participant AIDL as dAudioAIDLImpl
    participant Legacy as dAudioImpl

    DS->>Component: construct component
    Component->>Factory: Create(parent)
    alt Audio AIDL built and manager published
        Factory->>SM: checkService(IAudioMixerManager::serviceName)
        SM-->>Factory: manager available
        Factory->>AIDL: construct local state
        Factory->>AIDL: setAllCallbacks(bundle)
        Factory->>AIDL: getPersistenceValue()
        Note over DS,AIDL: Default construction/Configure path does not invoke AIDL InitialiseHAL
        opt explicit audio initialization entry point is called
            Component->>AIDL: InitialiseHAL() through Audio facade
            AIDL->>SM: acquire IAudioMixerManager
            AIDL->>AIDL: start Binder thread pool
            AIDL->>AIDL: enumerate mixers and output ports
            AIDL->>AIDL: cache capabilities and register listeners
            AIDL-->>Component: initialized callback through Audio
        end
    else Audio AIDL absent at build time or manager unavailable
        Factory->>Legacy: construct
        Legacy->>Legacy: InitialiseHAL() and dsAudioPortInit()
        Legacy->>Legacy: restore settings and register HAL callbacks
        Factory->>Legacy: setAllCallbacks(bundle)
        Factory->>Legacy: getPersistenceValue()
    end
    DS->>DS: Configure() starts DSController and power listener
```

When invoked, AIDL initialization publishes its device list only after successful enumeration. Partial initialization is unwound through local RAII objects; a subsequent explicit initialization call can retry. Successful initialization is idempotent. Port controllers are not opened until a write or DAP request needs one.

## Query Call Flow

Handle lookup uses the initialized adapter device list. Ordinary property reads use the read-side output object; content-format queries read the associated mixer. DAP queries additionally require controller ownership.

```mermaid
sequenceDiagram
    actor Client
    participant Consumer as Audio service or COM-RPC client
    participant DS as DeviceSettingsImp
    participant Component as DeviceSettingsAudioImpl
    participant Facade as Audio
    participant Adapter as AIDL or legacy adapter
    participant HAL as AIDL service or DS HAL

    Client->>Consumer: Audio query
    Consumer->>DS: IDeviceSettingsAudio request through Thunder
    DS->>Component: delegate query
    Component->>Facade: backend-independent operation
    Facade->>Adapter: GetAudioPort / GetAudioLevel / other query
    Adapter->>Adapter: validate handle and supported operation
    opt query requires HAL access
        Adapter->>HAL: getProperty / getCurrentSourceCodecs / DS getter
        HAL-->>Adapter: backend values and status
    end
    Adapter-->>Facade: converted output and Core error code
    Facade-->>Component: uint32 result
    Component-->>DS: hresult
    DS-->>Consumer: result
    Consumer-->>Client: query response
```

## Configuration Call Flow

Supported AIDL writes validate their ranges and advertised capabilities, acquire an exclusive physical-port controller lazily, and check both Binder status and the setter's boolean result. Typed DAP setters return Binder status without a separate boolean result.

```mermaid
sequenceDiagram
    participant Consumer as Audio service or COM-RPC client
    participant DS as DeviceSettingsImp / Audio facade
    participant Adapter as dAudioAIDLImpl
    participant Port as IAudioOutputPort
    participant Controller as IAudioOutputPortController
    participant DAP as IDolbyMs12_2_6_Dap
    participant Store as HostPersistence

    Consumer->>DS: audio configuration request
    DS->>Adapter: supported setter(handle, value)
    Adapter->>Adapter: validate input, handle, and advertised support
    opt controller not yet acquired
        Adapter->>Port: open(ControllerListener)
        Port-->>Adapter: exclusive controller or failure
    end
    alt output-port property
        Adapter->>Controller: setProperty(property, typed value)
        Controller-->>Adapter: Binder status and applied boolean
    else confirmed DAP control
        Adapter->>Controller: getDolbyMs12_2_6_Dap()
        Controller-->>Adapter: DAP interface
        Adapter->>DAP: getCapabilities() and supported typed setter
        DAP-->>Adapter: Binder status
    end
    opt successful operation with implemented persistence policy
        Adapter->>Store: persistHostProperty(key, value)
    end
    Adapter-->>DS: Core result
    DS-->>Consumer: hresult
```

If validation, exclusive open, or the HAL setter fails, the operation returns an error rather than proceeding as if it were applied. Legacy setters use the equivalent DS APIs and their own persistence rules.

## Asynchronous Event Flow

HAL event arrival is asynchronous relative to requests. The current component dispatch path invokes registered clients synchronously on the arriving callback thread; it does not submit each audio notification to a worker-pool job.

```mermaid
sequenceDiagram
    participant HAL as AIDL listener or legacy DS callback
    participant Adapter as HAL adapter
    participant Facade as Audio callback bundle
    participant Component as DeviceSettingsAudioImpl
    participant Sink as Registered Exchange INotification client

    HAL-->>Adapter: property, codec, or legacy audio event
    Adapter->>Adapter: validate semantics and convert HAL types
    Adapter-->>Facade: corresponding callback
    Facade-->>Component: Audio::INotification event
    Component->>Component: snapshot client list and AddRef under callback lock
    Component->>Component: release callback-list lock
    loop each registered client
        Component-->>Sink: corresponding Exchange notification
        Component->>Component: Release temporary client reference
    end
```

A consumer may translate these COM-RPC notifications to JSON-RPC events outside DS-Audio. The presence of logging notification handlers in the DeviceSettings plugin does not itself provide that translation.

## Threading And Ownership

- `DeviceSettingsAudioImpl` protects registration and client-list snapshots with `_callbackLock`. Registration retains a client reference; dispatch takes temporary references and releases the registration lock before invoking clients.
- `Audio` owns the selected `IPlatform` through `std::shared_ptr` and holds its parent notification interface by reference.
- AIDL `_initLock` serializes initialization; `_adminLock` protects device-list publication and lookup.
- Each AIDL device has `controlLock` for controller acquisition/property writes and `volumeLock` for requested-volume/ducking coordination.
- The shared `Events` object uses a recursive mutex around callback-bundle access and invocation. This lock is distinct from the component's client-registration lock.
- Binder callbacks use the process Binder thread pool started during production AIDL initialization. An injected manager allows local tests without a live service manager.
- Devices share a `MixerRegistration`, retaining the mixer and its event listener. Each device owns its output-port reference, port listener, and any acquired controller/listener.
- AIDL teardown first clears the callback bundle. Device destruction unregisters port listeners and closes acquired controllers; mixer-registration destruction unregisters mixer listeners.
- The legacy bridge uses static callback functions and stored global callback functions, not the AIDL per-device listener objects.
- With `DS_AUDIO_SETTINGS_PERSISTENCE`, the legacy volume-persistence worker uses atomics, a mutex, and a condition variable to coalesce writes; teardown stops and joins it before `dsAudioPortTerm()`.
- Neither backend changes ownership of player-managed resources on behalf of the other backend, and the facade does not switch backends during its lifetime.

## Failure And Fallback Behavior

- Backend selection is build-gated by `ENABLE_AUDIO_AIDL` and runtime-gated by `IAudioMixerManager` availability. `HalFactoryUtility` caches the service-specific decision.
- Missing Audio AIDL build dependencies or an unavailable manager select the legacy adapter during factory execution.
- A selected AIDL adapter does not fall back to the legacy HAL when initialization, an individual operation, or an exclusive open fails.
- Both initialization entry points return `void`; failures are logged. In particular, successful `DeviceSettingsImp::Configure()` does not establish that the AIDL audio device list has been initialized.
- Invalid/uninitialized handles, invalid ranges, or mismatched `PropertyValue` union tags are rejected with `Core::ERROR_BAD_REQUEST` in the relevant supported operations.
- Unsupported mappings, unadvertised controls, and Binder `EX_UNSUPPORTED_OPERATION` return `Core::ERROR_NOT_SUPPORTED`.
- Other Binder failures and setters returning `applied == false` map to `Core::ERROR_GENERAL`.
- Unsettled connection states and missing persisted/manual-mode defaults can return `Core::ERROR_UNAVAILABLE`; they are not reported as a successful disconnected state or a guessed format.
- Runtime service loss is surfaced by subsequent calls. Automatic Binder-death recovery, re-enumeration after a successful initialization, and dynamic backend switching are not implemented.

## Audio State And Persistence

- **Shared store:** `HostPersistence` normally reads/writes `/opt/persistent/ds/hostData`, with `/etc/hostDataDefault` for platform defaults. HDD-configured products use `/tmp/mnt/diska3/persistent/ds/hostData` for the user store.
- **Legacy backend:** Initialization loads persistence and applies legacy audio configuration. With persistence enabled, volume changes are cached and coalesced with a three-second delay before store writes.
- **AIDL backend:** `getPersistenceValue()` loads the store, but does not replay all legacy settings into hardware. Output capabilities are cached during enumeration; ordinary current property values are read from the HAL.
- **Stereo mode:** Explicitly persisted settings use `<port>.AudioMode` and `<port>.AudioMode.AUTO`, for example `HDMI0.AudioMode` and `HDMI_ARC0.AudioMode.AUTO`. Leaving AUTO restores the stored/default manual selection and fails if none can be resolved.
- **Port enable:** `audio.<portName>.isEnabled` stores a preference separately from applying the hardware property. When both user/default preferences are absent, the legacy default policy is enabled.
- **MS12 profile:** `audio.MS12Profile` selects the persistence profile; a successful AIDL profile change updates this key. Output-port profile support and allowed names come from capabilities.
- **Profile-dependent settings:** Dialog enhancement, bass, volume leveller, and surround virtualizer use `audio.<profile>.<setting>` keys. The profile defaults to `Off` when no user profile is stored.
- **Reset policy:** Reset methods read the current profile's default values and call the supported setters. Missing defaults use the legacy RPC reset value 0, not an assumed native HAL reset value.
- **Ducking state:** Per-device requested volume, ducking type, and level are in memory. Relative ducking applies `requested * level / 100`; absolute ducking applies `min(requested, level)`. Repeated requests retain the baseline, and stopping restores the latest requested volume. Mute remains separate.
- **ARC identity:** `GetAudioHDMIARCPortId()` reads the default `HDMIARC.port.Id`; it is not an AIDL output handle or ARC capability enumeration.

## Build Integration

[`CMakeLists.txt`](CMakeLists.txt) enables Audio AIDL only when all required generated headers and libraries are found:

| Dependency | Baseline / role |
| --- | --- |
| Audio Mixer | 0.3.0.0; mixer manager, physical ports, controller/listener interfaces, and typed Dolby MS12 2.6 DAP |
| Audio Sink | 0.2.0.0; generated-interface dependency, not an owned playback session |
| Audio Decoder | 0.2.0.0; codec types and generated-interface dependency |
| AV Clock | 0.2.0.1; transitive generated-interface dependency |
| Common | 0.2.0.0; `PropertyValue` and shared AIDL types |
| Android Binder | Binder headers, `libbinder`, and `libutils` |

When found, the implementation target defines `ENABLE_AUDIO_AIDL`, compiles [`hal/dAudioAIDLImpl.cpp`](hal/dAudioAIDLImpl.cpp), and links the baseline libraries. The implementation target uses C++17 for generated `std::optional` and union/variant types. If the Audio AIDL dependency set is incomplete, the Audio factory remains legacy-only; this does not remove other DeviceSettings components' AIDL dependencies.

The optional `${NAMESPACE}AudioAIDLTests` executable is excluded from default builds and can be requested explicitly. It builds the audio adapter with injected local interfaces using the existing GLib dependency, independently of the Thunder L1 test plugin. Its source is [`test_dAudioAIDLImpl.cpp`](../Tests/L1Tests/tests/test_dAudioAIDLImpl.cpp); tests cover routing/cleanup, write validation, typed delay properties, physical hotplug, DAP capability gating, ducking restoration, and initialization rollback.
