# RDK EntServices DeviceSettings - Architecture

## Overview

The DeviceSettings component is a Thunder plugin that exposes device settings and front-panel related functionality through the WPEFramework service model.

## System Architecture

```text
Client Applications
  -> JSON-RPC / COM-RPC
  -> Thunder Core
  -> DeviceSettings plugin layer
  -> DeviceSettings implementation layer
  -> Helper / DS / IARM / HAL layer
  -> Hardware and system services
```

## Core Components

### Plugin Layer

- `plugin/DeviceSettings/DeviceSettings.cpp` owns activation, deactivation, and external interface acquisition.
- `plugin/DeviceSettings/Module.cpp` and `Module.h` define the Thunder module identity.

### Implementation Layer

- `plugin/DeviceSettings/DeviceSettingsImplementation.cpp` owns the `Exchange::IDeviceSettings` contract.
- The component-specific implementation files delegate to the lower-level helpers and HAL adapters.

### Helper Layer

- `plugin/DeviceSettings/Audio.cpp`, `Display.cpp`, `Host.cpp`, `VideoPort.cpp`, `VideoDevice.cpp`, `HdmiIn.cpp`, and `CompositeIn.cpp` provide the device-specific logic.
- `DSController.cpp` and `DSPwrEventListener.cpp` coordinate system and power-state behavior.

## Build Model

The repository is structured as separate build targets for the Thunder shell and the implementation library, with the plugin configured from the repository root.

## Integration Points

- Thunder plugin lifecycle and service registration.
- COM-RPC access to the `Exchange::IDeviceSettings` interface and its subinterfaces.
- DS and IARM integration for hardware-backed operations.

## Audio AIDL backend

`Audio::Create()` selects `plugin/hal/dAudioAIDLImpl.h` and
`plugin/hal/dAudioAIDLImpl.cpp` when the optional AIDL dependencies were built
and `IAudioMixerManager` is published; otherwise it preserves the legacy
`dAudioImpl` backend. Initialization is dispatched through `dAudio::IPlatform`,
without casting an AIDL instance to the legacy implementation.

The baseline is audiomixer 0.3.0.0, audiosink 0.2.0.0, audiodecoder 0.2.0.0,
common 0.2.0.0, and avclock 0.2.0.1. The implementation follows the supplied
DeviceSettings Audio Final API Mapping, with these ownership boundaries:

- Physical outputs are enumerated by mixer, then selected by advertised port
  type and zero-based index. Handles are adapter-local, not cast pointers or
  assumed-equal sink/output IDs. Unsupported AIDL port types are not exposed.
- DeviceSettings acquires an output-port controller lazily for writes and DAP
  access, and releases every acquired controller and registered listener on
  teardown. Failed exclusive opens are reported, not bypassed.
- Volume, mute, and enable use the advertised output-port `VOLUME` (integer
  0-100, fractional legacy values rounded), `MUTE`, and `ENABLED` properties.
  This intentionally differs from the spreadsheet's playback-session mapping:
  no sink, mixer playback, or decoder session is opened or stopped.
- Delay uses per-port `DELAY_MS`, never render latency or queue depth.
  Stereo/auto use `OUTPUT_FORMAT`; leaving AUTO restores the persisted manual
  mode and fails if none exists. MS12 profiles and confirmed DAP controls use
  typed interfaces and advertised capabilities. Reset operations use profile
  defaults, falling back to the legacy RPC value 0 when a default is absent.
- Physical hotplug uses `CONNECTION_STATE`; content-format notifications use
  mixer input-codec callbacks. TrueHD/MAT/AC4 codecs alone do not prove active
  Atmos metadata. Boolean output Atmos support is not reported as the legacy
  granular sink capability or Atmos-caps event.
- Ducking is middleware-managed per physical output using volume writes. Repeated
  duck requests retain the original level, and user volume changes during ducking
  update the level restored on stop. Mute is a separate property.
- Gain, associated mixing, languages, and mixer writes/levels return
  `ERROR_NOT_SUPPORTED` until playback resource/controller coordination is
  supplied. This adapter does not take ownership of a player's resources.
- Compression (#883), provisional Dolby Volume/LE (#839), granular Atmos
  capability/events (#881), MONO/UNKNOWN stereo modes (#860), MS11/MS12 decode
  identification, delay offsets, and ARC-type enumeration are explicitly
  unsupported rather than inferred from unrelated controls. Audio capability
  flags describe only advertised output formats/processors, not decoder support.
- SAD and Atmos-output changes need a separate HDMI-input EDID transformation
  and checksum policy (#865); they are not implemented as Atmos lock.
  Arbitrary MS12 profile-setting overrides likewise remain unsupported.
- Explicit port-enable persistence, stereo mode/auto persistence, profile
  selection, and profile-dependent reset defaults use HostPersistence. Loading
  the store does not automatically replay every legacy setting into hardware.

## Testing

When Audio AIDL dependencies are available, build the standalone
`${NAMESPACE}AudioAIDLTests` target explicitly (it is excluded from default builds).
It uses the existing GLib dependency and injected local AIDL interfaces, without
a service manager, playback sessions, hardware, or persistent-store writes.
Run the executable on the target or with a matching sysroot loader and library
path. It does not depend on the Thunder L1 test plugin configuration.

The component should be validated with the same layered approach used by the other entservices repositories: unit-style coverage for helper logic and integration coverage for the plugin entry point.