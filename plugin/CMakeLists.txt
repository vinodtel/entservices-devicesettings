# If not stated otherwise in this file or this component's LICENSE file the
# following copyright and licenses apply:
#
# Copyright 2024 RDK Management
#
# Licensed under the Apache License, Version 2.0 (the "License"); you may not
# use this file except in compliance with the License. You may obtain a copy of
# the License at
#
# http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS, WITHOUT
# WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied. See the
# License for the specific language governing permissions and limitations under
# the License.

set(PLUGIN_NAME DeviceSettings)
set(MODULE_NAME ${NAMESPACE}${PLUGIN_NAME})
set(PLUGIN_IMPLEMENTATION ${MODULE_NAME}Imp)

set(PLUGIN_DEVICESETTINGS_AUTOSTART "true" CACHE STRING "Automatically start DeviceSettings plugin")
set(PLUGIN_DEVICESETTINGS_STARTUPORDER "15" CACHE STRING "To configure startup order of DeviceSettings plugin")
set(PLUGIN_DEVICESETTINGS_MODE "Local" CACHE STRING "Controls if the plugin should run in its own process, in process or remote")

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

find_package(${NAMESPACE}Plugins REQUIRED)
find_package(${NAMESPACE}Definitions REQUIRED)
find_package(CompileSettingsDebug CONFIG REQUIRED)
find_package(WPEFrameworkHelpers REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(GLIB2 REQUIRED glib-2.0)
find_library(PROCPS_LIBRARIES NAMES procps)
find_library(OEMHAL_LIBRARIES NAMES ds-hal)
find_library(TELEMETRY_LIBRARIES NAMES telemetry_msgsender)

add_library(${MODULE_NAME} SHARED
    Module.cpp
    DeviceSettings.cpp)

set_target_properties(${MODULE_NAME} PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED YES)
target_link_libraries(${MODULE_NAME}
    PRIVATE
        CompileSettingsDebug::CompileSettingsDebug
        ${NAMESPACE}Plugins::${NAMESPACE}Plugins
        ${NAMESPACE}Definitions::${NAMESPACE}Definitions)

install(TARGETS ${MODULE_NAME}
    DESTINATION ${CMAKE_INSTALL_PREFIX}/lib/${STORAGE_DIRECTORY}/plugins)

add_library(${PLUGIN_IMPLEMENTATION} SHARED
    Module.cpp
    DeviceSettingsImplementation.cpp
    DeviceSettingsHALConfig.cpp
    DeviceSettingsHdmiStatus.cpp
    DeviceSettingsFPDImplementation.cpp
    DeviceSettingsVideoPortImplementation.cpp
    DeviceSettingsVideoDeviceImplementation.cpp
    DeviceSettingsHdmiInImplementation.cpp
    DeviceSettingsAudioImplementation.cpp
    DeviceSettingsHostImplementation.cpp
    DeviceSettingsDisplayImplementation.cpp
    DeviceSettingsCompositeInImplementation.cpp
    fpd.cpp
    VideoPort.cpp
    VideoDevice.cpp
    HdmiIn.cpp
    Audio.cpp
    Host.cpp
    Display.cpp
    CompositeIn.cpp
    DSController.cpp
    DSPwrEventListener.cpp
    DSProductTraitsHandler.cpp
    HalFactoryUtility.cpp
    hal/ServiceManagerCheck.cpp
    )

include_directories(
    ${CMAKE_CURRENT_LIST_DIR}
)

# DS HAL headers (dsUtl.h, dsError.h, dsTypes.h etc.) — previously pulled in by
# find_package(DS) via DS_INCLUDE_DIRS. Now resolved directly without the full DS package.
find_path(DSHAL_INCLUDE_DIRS
    NAMES dsTypes.h
    PATHS
        ${CMAKE_SOURCE_DIR}/../rdk-halif-device_settings/include
        ${CMAKE_SYSROOT}/usr/include
    PATH_SUFFIXES
        rdk/ds
        rdk/halif/ds-hal)
if(NOT DSHAL_INCLUDE_DIRS)
    message(FATAL_ERROR "DS HAL headers not found (dsTypes.h). Check sysroot.")
endif()

# Add current directory to target include directories for proper header resolution
target_include_directories(${PLUGIN_IMPLEMENTATION} PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}
    ${DSHAL_INCLUDE_DIRS}
    ${CMAKE_SOURCE_DIR}/../rdk-halif-device_settings/include
    ${CMAKE_SOURCE_DIR}/../devicesettings/ds/include
    ${GLIB2_INCLUDE_DIRS}
)

target_compile_definitions(${PLUGIN_IMPLEMENTATION} PRIVATE GLIB_AVAILABLE DS_AUDIO_SETTINGS_PERSISTENCE)

set_target_properties(${PLUGIN_IMPLEMENTATION} PROPERTIES
    CXX_STANDARD 17
        CXX_STANDARD_REQUIRED YES)

find_path(COMMON_AIDL_INCLUDE_DIR
    NAMES com/rdk/hal/PropertyValue.h
    PATHS ${CMAKE_SYSROOT}/usr/include
    PATH_SUFFIXES
        mw/common/0.2.0.0/include
        vendor/common/0.2.0.0/include)
find_path(ANDROID_BINDER_INCLUDE_DIR
    NAMES binder/IServiceManager.h
    PATHS ${CMAKE_SYSROOT}/usr/include
    PATH_SUFFIXES mw/include)

find_library(COMMON_AIDL_LIBRARY
    NAMES common-v0.2.0.0-cpp
    PATHS ${CMAKE_SYSROOT}/usr/lib
    PATH_SUFFIXES mw/rdk-halif-aidl vendor/rdk-halif-aidl)
find_library(ANDROID_BINDER_LIBRARY
    NAMES binder
    PATHS ${CMAKE_SYSROOT}/usr/mw/lib/binder)
find_library(ANDROID_UTILS_LIBRARY
    NAMES utils
    PATHS ${CMAKE_SYSROOT}/usr/mw/lib/binder)

# HDMI Output AIDL is optional. Runtime selection still falls back to the legacy DS HAL
# (dVideoPortImpl/dVideoDeviceImpl) when the generated interfaces are built in but the
# service is not published.
find_path(HDMIOUTPUT_AIDL_INCLUDE_DIR
    NAMES com/rdk/hal/hdmioutput/IHDMIOutputManager.h
    PATHS ${CMAKE_SYSROOT}/usr/include
    PATH_SUFFIXES
        mw/hdmioutput/0.1.0.0/include
        vendor/hdmioutput/0.1.0.0/include)

find_library(HDMIOUTPUT_AIDL_LIBRARY
    NAMES hdmioutput-v0.1.0.0-cpp
    PATHS ${CMAKE_SYSROOT}/usr/lib
    PATH_SUFFIXES mw/rdk-halif-aidl vendor/rdk-halif-aidl)

message(STATUS "Enabling HDMI Output AIDL HAL support")
target_sources(${PLUGIN_IMPLEMENTATION} PRIVATE hal/hdmioutput_helper.cpp)
target_sources(${PLUGIN_IMPLEMENTATION} PRIVATE hal/dVideoPortAIDLConfig.cpp)
target_compile_definitions(${PLUGIN_IMPLEMENTATION} PRIVATE ENABLE_HDMIOUTPUT_AIDL)
target_include_directories(${PLUGIN_IMPLEMENTATION} PRIVATE
    ${HDMIOUTPUT_AIDL_INCLUDE_DIR}
    ${COMMON_AIDL_INCLUDE_DIR}
    ${ANDROID_BINDER_INCLUDE_DIR})
target_link_libraries(${PLUGIN_IMPLEMENTATION} PRIVATE
    ${HDMIOUTPUT_AIDL_LIBRARY}
    ${COMMON_AIDL_LIBRARY}
    ${ANDROID_BINDER_LIBRARY}
    ${ANDROID_UTILS_LIBRARY})
set_target_properties(${PLUGIN_IMPLEMENTATION} PROPERTIES CXX_STANDARD 17)

# HDMI Input AIDL is optional for Host HAL. Runtime selection falls back to DS HAL
# (dHostImpl) when the AIDL interfaces are built in but the service is not published.
find_path(HDMIINPUT_AIDL_INCLUDE_DIR
    NAMES com/rdk/hal/hdmiinput/IHDMIInput.h
    PATHS ${CMAKE_SYSROOT}/usr/include
    PATH_SUFFIXES
        mw/hdmiinput/0.1.0.0/include
        vendor/hdmiinput/0.1.0.0/include)

find_library(HDMIINPUT_AIDL_LIBRARY
    NAMES hdmiinput-v0.1.0.0-cpp
    PATHS ${CMAKE_SYSROOT}/usr/lib
    PATH_SUFFIXES mw/rdk-halif-aidl vendor/rdk-halif-aidl)

message(STATUS "Enabling HDMI Input AIDL HAL support")
target_compile_definitions(${PLUGIN_IMPLEMENTATION} PRIVATE ENABLE_HDMIINPUT_AIDL)
target_include_directories(${PLUGIN_IMPLEMENTATION} PRIVATE
    ${HDMIINPUT_AIDL_INCLUDE_DIR}
    ${COMMON_AIDL_INCLUDE_DIR}
    ${ANDROID_BINDER_INCLUDE_DIR})
target_link_libraries(${PLUGIN_IMPLEMENTATION} PRIVATE
    ${HDMIINPUT_AIDL_LIBRARY}
    ${COMMON_AIDL_LIBRARY}
    ${ANDROID_BINDER_LIBRARY}
    ${ANDROID_UTILS_LIBRARY})
set_target_properties(${PLUGIN_IMPLEMENTATION} PROPERTIES CXX_STANDARD 17)

target_sources(${PLUGIN_IMPLEMENTATION} PRIVATE hal/dHostAIDLImpl.cpp)

# Display AIDL (dDisplayAIDLImpl) is built on the HDMI Output HAL plus the Panel HAL
# (IPanelOutput.getFactoryInterface). IPanelOutput references videodecoder::DynamicRange.
find_path(PANEL_AIDL_INCLUDE_DIR
    NAMES com/rdk/hal/panel/IPanelOutput.h
    PATHS ${CMAKE_SYSROOT}/usr/include
    PATH_SUFFIXES
        mw/panel/0.1.0.0/include
        vendor/panel/0.1.0.0/include)
find_path(VIDEODECODER_AIDL_INCLUDE_DIR
    NAMES com/rdk/hal/videodecoder/DynamicRange.h
    PATHS ${CMAKE_SYSROOT}/usr/include
    PATH_SUFFIXES
        mw/videodecoder/0.2.0.1/include
        vendor/videodecoder/0.2.0.1/include)

find_library(PANEL_AIDL_LIBRARY
    NAMES panel-v0.1.0.0-cpp
    PATHS ${CMAKE_SYSROOT}/usr/lib
    PATH_SUFFIXES mw/rdk-halif-aidl vendor/rdk-halif-aidl)
find_library(VIDEODECODER_AIDL_LIBRARY
    NAMES videodecoder-v0.2.0.1-cpp
    PATHS ${CMAKE_SYSROOT}/usr/lib
    PATH_SUFFIXES mw/rdk-halif-aidl vendor/rdk-halif-aidl)

message(STATUS "Enabling Display AIDL HAL support")
target_sources(${PLUGIN_IMPLEMENTATION} PRIVATE hal/dDisplayAIDLImpl.cpp)
target_include_directories(${PLUGIN_IMPLEMENTATION} PRIVATE
    ${HDMIOUTPUT_AIDL_INCLUDE_DIR}
    ${PANEL_AIDL_INCLUDE_DIR}
    ${VIDEODECODER_AIDL_INCLUDE_DIR}
    ${COMMON_AIDL_INCLUDE_DIR}
    ${ANDROID_BINDER_INCLUDE_DIR})
target_link_libraries(${PLUGIN_IMPLEMENTATION} PRIVATE
    ${HDMIOUTPUT_AIDL_LIBRARY}
    ${PANEL_AIDL_LIBRARY}
    ${VIDEODECODER_AIDL_LIBRARY}
    ${COMMON_AIDL_LIBRARY}
    ${ANDROID_BINDER_LIBRARY}
    ${ANDROID_UTILS_LIBRARY})
set_target_properties(${PLUGIN_IMPLEMENTATION} PROPERTIES CXX_STANDARD 17)

# Audio AIDL is optional; use the legacy backend when the baseline is absent.
find_path(AUDIOMIXER_AIDL_INCLUDE_DIR
    NAMES com/rdk/hal/audiomixer/IAudioMixerManager.h
    PATHS ${CMAKE_SYSROOT}/usr/include
    PATH_SUFFIXES mw/audiomixer/0.3.0.0/include vendor/audiomixer/0.3.0.0/include)
find_path(AUDIOSINK_AIDL_INCLUDE_DIR
    NAMES com/rdk/hal/audiosink/IAudioSink.h
    PATHS ${CMAKE_SYSROOT}/usr/include
    PATH_SUFFIXES mw/audiosink/0.2.0.0/include vendor/audiosink/0.2.0.0/include)
find_path(AUDIODECODER_AIDL_INCLUDE_DIR
    NAMES com/rdk/hal/audiodecoder/IAudioDecoder.h
    PATHS ${CMAKE_SYSROOT}/usr/include
    PATH_SUFFIXES mw/audiodecoder/0.2.0.0/include vendor/audiodecoder/0.2.0.0/include)
find_path(AVCLOCK_AIDL_INCLUDE_DIR
    NAMES com/rdk/hal/avclock/IAVClock.h
    PATHS ${CMAKE_SYSROOT}/usr/include
    PATH_SUFFIXES mw/avclock/0.2.0.1/include vendor/avclock/0.2.0.1/include)
find_library(AUDIOMIXER_AIDL_LIBRARY
    NAMES audiomixer-v0.3.0.0-cpp
    PATHS ${CMAKE_SYSROOT}/usr/lib
    PATH_SUFFIXES mw/rdk-halif-aidl vendor/rdk-halif-aidl)
find_library(AUDIOSINK_AIDL_LIBRARY
    NAMES audiosink-v0.2.0.0-cpp
    PATHS ${CMAKE_SYSROOT}/usr/lib
    PATH_SUFFIXES mw/rdk-halif-aidl vendor/rdk-halif-aidl)
find_library(AUDIODECODER_AIDL_LIBRARY
    NAMES audiodecoder-v0.2.0.0-cpp
    PATHS ${CMAKE_SYSROOT}/usr/lib
    PATH_SUFFIXES mw/rdk-halif-aidl vendor/rdk-halif-aidl)
find_library(AVCLOCK_AIDL_LIBRARY
    NAMES avclock-v0.2.0.1-cpp
    PATHS ${CMAKE_SYSROOT}/usr/lib
    PATH_SUFFIXES mw/rdk-halif-aidl vendor/rdk-halif-aidl)

if(AUDIOMIXER_AIDL_INCLUDE_DIR AND AUDIOSINK_AIDL_INCLUDE_DIR
    AND AUDIODECODER_AIDL_INCLUDE_DIR AND AVCLOCK_AIDL_INCLUDE_DIR
    AND AUDIOMIXER_AIDL_LIBRARY AND AUDIOSINK_AIDL_LIBRARY
    AND AUDIODECODER_AIDL_LIBRARY AND AVCLOCK_AIDL_LIBRARY
    AND COMMON_AIDL_INCLUDE_DIR AND COMMON_AIDL_LIBRARY
    AND ANDROID_BINDER_INCLUDE_DIR AND ANDROID_BINDER_LIBRARY AND ANDROID_UTILS_LIBRARY)
    message(STATUS "Enabling Audio AIDL HAL support")
    target_sources(${PLUGIN_IMPLEMENTATION} PRIVATE hal/dAudioAIDLImpl.cpp)
    target_compile_definitions(${PLUGIN_IMPLEMENTATION} PRIVATE ENABLE_AUDIO_AIDL)
    target_include_directories(${PLUGIN_IMPLEMENTATION} PRIVATE
        ${AUDIOMIXER_AIDL_INCLUDE_DIR}
        ${AUDIOSINK_AIDL_INCLUDE_DIR}
        ${AUDIODECODER_AIDL_INCLUDE_DIR}
        ${AVCLOCK_AIDL_INCLUDE_DIR}
        ${COMMON_AIDL_INCLUDE_DIR}
        ${ANDROID_BINDER_INCLUDE_DIR})
    target_link_libraries(${PLUGIN_IMPLEMENTATION} PRIVATE
        ${AUDIOMIXER_AIDL_LIBRARY}
        ${AUDIOSINK_AIDL_LIBRARY}
        ${AUDIODECODER_AIDL_LIBRARY}
        ${AVCLOCK_AIDL_LIBRARY}
        ${COMMON_AIDL_LIBRARY}
        ${ANDROID_BINDER_LIBRARY}
        ${ANDROID_UTILS_LIBRARY})

    # Isolate HAL tests from playback services and the Thunder test plugin.
    add_executable(${NAMESPACE}AudioAIDLTests EXCLUDE_FROM_ALL
        ${CMAKE_SOURCE_DIR}/Tests/L1Tests/tests/test_dAudioAIDLImpl.cpp
        hal/dAudioAIDLImpl.cpp
        Module.cpp)
    get_target_property(AUDIO_TEST_INCLUDES ${PLUGIN_IMPLEMENTATION} INCLUDE_DIRECTORIES)
    get_target_property(AUDIO_TEST_DEFINITIONS ${PLUGIN_IMPLEMENTATION} COMPILE_DEFINITIONS)
    target_include_directories(${NAMESPACE}AudioAIDLTests PRIVATE ${AUDIO_TEST_INCLUDES})
    target_compile_definitions(${NAMESPACE}AudioAIDLTests PRIVATE ${AUDIO_TEST_DEFINITIONS})
    set_target_properties(${NAMESPACE}AudioAIDLTests PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES)
    target_link_libraries(${NAMESPACE}AudioAIDLTests PRIVATE
        ${NAMESPACE}Plugins::${NAMESPACE}Plugins
        ${GLIB2_LIBRARIES}
        ${AUDIOMIXER_AIDL_LIBRARY}
        ${AUDIOSINK_AIDL_LIBRARY}
        ${AUDIODECODER_AIDL_LIBRARY}
        ${AVCLOCK_AIDL_LIBRARY}
        ${COMMON_AIDL_LIBRARY}
        ${ANDROID_BINDER_LIBRARY}
        ${ANDROID_UTILS_LIBRARY})
    get_filename_component(ANDROID_BINDER_LIBRARY_DIR "${ANDROID_BINDER_LIBRARY}" DIRECTORY)
    set_property(TARGET ${NAMESPACE}AudioAIDLTests APPEND_STRING PROPERTY
        LINK_FLAGS " -Wl,-rpath-link,${ANDROID_BINDER_LIBRARY_DIR}")
else()
    message(STATUS "Audio AIDL baseline unavailable; using legacy Audio DS HAL")
endif()

#if(RDK_SERVICES_L1_TEST OR RDK_SERVICE_L2_TEST)
#
#    target_compile_definitions(${PLUGIN_IMPLEMENTATION}
#                               PUBLIC
#                                 PLATCO_BOOTTO_STANDBY
#                                 ENABLE_THERMAL_PROTECTION
#                                 OFFLINE_MAINT_REBOOT)
#
#   find_library(TESTMOCKLIB_LIBRARIES NAMES TestMocklib)
#   if (TESTMOCKLIB_LIBRARIES)
#       message ("linking mock libraries ${TESTMOCKLIB_LIBRARIES} library")
#       target_link_libraries(${PLUGIN_IMPLEMENTATION} PRIVATE ${TESTMOCKLIB_LIBRARIES})
#   else (TESTMOCKLIB_LIBRARIES)
#       message ("Require ${TESTMOCKLIB_LIBRARIES} library")
#   endif ()
#endif ()

if(PROCPS_LIBRARIES)
    target_link_libraries(${PLUGIN_IMPLEMENTATION} PRIVATE ${PROCPS_LIBRARIES})
endif()

if(TELEMETRY_LIBRARIES)
    target_link_libraries(${PLUGIN_IMPLEMENTATION} PRIVATE ${TELEMETRY_LIBRARIES})
endif()

if (MFR_FOUND)
  target_link_libraries(${PLUGIN_IMPLEMENTATION} PRIVATE ${MFR_LIBRARIES})
  target_include_directories(${PLUGIN_IMPLEMENTATION} PRIVATE ${MFR_INCLUDE_DIRS})
endif()

if(NOT CMAKE_DISABLE_FIND_PACKAGE_IARMBus)
    find_package(IARMBus REQUIRED)
    target_include_directories(${PLUGIN_IMPLEMENTATION} PRIVATE ${IARMBUS_INCLUDE_DIRS})
    target_link_libraries(${PLUGIN_IMPLEMENTATION} PRIVATE ${IARMBUS_LIBRARIES})
endif()

# AIDL / binder includes — mirrors AIDL_INCLUDE in the old-arch Makefile
find_path(AIDL_INCLUDE_DIR NAMES com/rdk/hal/hdmiinput/IHDMIInputManager.h
    PATH_SUFFIXES rdk-halif-aidl)
find_path(BINDER_INCLUDE_DIR NAMES binder/IServiceManager.h
    PATH_SUFFIXES binder_sdk android)
if(AIDL_INCLUDE_DIR AND BINDER_INCLUDE_DIR)
    target_include_directories(${PLUGIN_IMPLEMENTATION} PRIVATE
        ${AIDL_INCLUDE_DIR}
        ${BINDER_INCLUDE_DIR})
else()
    message(WARNING "AIDL or binder headers not found — AIDL path in dHdmiInImpl will be inactive")
endif()

find_library(BINDER_LIBRARY NAMES binder)
find_library(UTILS_LIBRARY  NAMES utils)
find_library(HAL_AIDL_LIBRARY NAMES hal_aidl)
if(BINDER_LIBRARY)
    target_link_libraries(${PLUGIN_IMPLEMENTATION} PRIVATE ${BINDER_LIBRARY})
endif()
if(UTILS_LIBRARY)
    target_link_libraries(${PLUGIN_IMPLEMENTATION} PRIVATE ${UTILS_LIBRARY})
endif()
if(HAL_AIDL_LIBRARY)
    target_link_libraries(${PLUGIN_IMPLEMENTATION} PRIVATE ${HAL_AIDL_LIBRARY})
endif()

# Binder/AIDL headers are pulled in through dHdmiInImpl.h, so the full
# implementation target needs C++17 rather than only a couple of sources.

if(DSHALSRV_LIBRARIES)
    target_link_libraries(${PLUGIN_IMPLEMENTATION} PRIVATE ${DSHALSRV_LIBRARIES})
endif()

if(OEMHAL_LIBRARIES AND NOT OEMHAL_LIBRARIES MATCHES "-NOTFOUND$")
    target_link_libraries(${PLUGIN_IMPLEMENTATION} PRIVATE ${OEMHAL_LIBRARIES})
endif()

target_link_libraries(${PLUGIN_IMPLEMENTATION}
    PRIVATE
        CompileSettingsDebug::CompileSettingsDebug
        ${NAMESPACE}Plugins::${NAMESPACE}Plugins
        WPEFrameworkHelpers::WPEFrameworkHelpers
        ${GLIB2_LIBRARIES})

install(TARGETS ${PLUGIN_IMPLEMENTATION}
    DESTINATION ${CMAKE_INSTALL_PREFIX}/lib/${STORAGE_DIRECTORY}/plugins)

write_config(PLUGINS ${PLUGIN_NAME})
