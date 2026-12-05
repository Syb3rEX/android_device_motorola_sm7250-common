/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "AHAL_MlRouter"

#include <algorithm>
#include <cmath>

#include <android-base/logging.h>
#include <android-base/strings.h>
#include <audio_route/audio_route.h>
#include <tinyalsa/asoundlib.h>

#include "Router.h"
#include "StreamMl.h"

using aidl::android::media::audio::common::AudioDevice;
using aidl::android::media::audio::common::AudioDeviceDescription;
using aidl::android::media::audio::common::AudioDeviceType;

namespace aidl::android::hardware::audio::core::ml {

namespace {

constexpr char kMixerPaths[] = "/vendor/etc/mixer_paths.xml";

// Key of the voice call among the active stream paths
constexpr char kVoiceKey = 0;

// In-call controls (not in mixer_paths.xml, so reapplied after every reset)
constexpr char kVoiceUplinkSwitch[] = "VoiceMMode1 Capture Switch";
// Gains on the call's output paths: the RX macro of the earpiece (RX0) and
// headphones (RX0/RX1), 84 = 0 dB in 1 dB steps, and the speaker amplifier
// (aw882xx, fed by the DSP directly), 180 = 0 dB in 0.5 dB steps
struct VoiceGainCtl {
    const char* name;
    int zeroDb;
    int stepsPerDb;
};
constexpr VoiceGainCtl kVoiceGainCtls[] = {
        {"RX_RX0 Digital Volume", 84, 1},
        {"RX_RX1 Digital Volume", 84, 1},
        {"Speaker Playback Volume", 180, 2},
};
constexpr int kVoiceVolumeRangeDb = 24;
// Uplink processing of the voice DSP: with the kernel default, single mic
// echo cancelling (VSS_IVOCPROC_TOPOLOGY_ID_TX_SM_ECNS), the uplink is silent
// (no calibration is loaded), so the mic goes out unprocessed (..._ID_NONE)
constexpr char kVoiceTxTopology[] = "VoiceMMode1 TX Topology";
constexpr int kVoiceTxTopologyNone = 0x00010F70;

void setCtl(struct mixer* mixer, const char* name, int value) {
    struct mixer_ctl* ctl = mixer_get_ctl_by_name(mixer, name);
    if (ctl == nullptr) {
        LOG(ERROR) << "setCtl: no control \"" << name << "\"";
        return;
    }
    for (unsigned int i = 0; i < mixer_ctl_get_num_values(ctl); i++) {
        if (mixer_ctl_set_value(ctl, i, value) != 0) {
            LOG(ERROR) << "setCtl: \"" << name << "\" = " << value << " failed";
        }
    }
}

std::string deviceName(const AudioDevice& device) {
    const bool analog = device.type.connection == AudioDeviceDescription::CONNECTION_ANALOG;
    switch (device.type.type) {
        case AudioDeviceType::OUT_SPEAKER:
            return "speaker";
        case AudioDeviceType::OUT_SPEAKER_EARPIECE:
            return "handset";
        case AudioDeviceType::OUT_HEADSET:
        case AudioDeviceType::OUT_HEADPHONE:
            return analog ? "headphones" : "";
        case AudioDeviceType::IN_MICROPHONE:
            return "handset-mic";
        case AudioDeviceType::IN_MICROPHONE_BACK:
            return "speaker-mic";
        case AudioDeviceType::IN_HEADSET:
            return analog ? "headset-mic" : "";
        default:
            return "";
    }
}

}  // namespace

Router& Router::getInstance() {
    static Router instance;
    return instance;
}

Router::Router() {
    std::lock_guard l(mLock);
    mRoute = audio_route_init(kAlsaCard, kMixerPaths);
    if (mRoute == nullptr) {
        LOG(ERROR) << __func__ << ": failed to load " << kMixerPaths << " for card " << kAlsaCard;
    }
    mMixer = mixer_open(kAlsaCard);
    if (mMixer == nullptr) {
        LOG(ERROR) << __func__ << ": failed to open the mixer of card " << kAlsaCard;
    }
}

std::vector<std::string> Router::devicePathsLocked(const std::vector<AudioDevice>& devices,
                                                  std::string* combined) {
    std::vector<std::string> names;
    for (const auto& device : devices) {
        if (auto name = deviceName(device); !name.empty() &&
                                            std::find(names.begin(), names.end(), name) ==
                                                    names.end()) {
            names.push_back(std::move(name));
        }
    }
    combined->clear();
    for (const auto& name : names) {
        combined->append(combined->empty() ? "" : "-and-").append(name);
    }
    std::vector<std::string> paths;
    for (const auto& name : names) {
        if (audio_route_supports_path(mRoute, name.c_str()) == 0) paths.push_back(name);
    }
    return paths;
}

void Router::setActive(const void* stream, bool isInput, const std::vector<AudioDevice>& devices) {
    std::lock_guard l(mLock);
    if (mRoute == nullptr) return;
    std::string combined;
    std::vector<std::string> devicePaths = devicePathsLocked(devices, &combined);
    // Use case path: device specific when the XML has one ("deep-buffer-playback handset").
    const std::string useCase = isInput ? "audio-record" : "deep-buffer-playback";
    std::vector<std::string> paths;
    if (const std::string specific = useCase + " " + combined;
        !combined.empty() && audio_route_supports_path(mRoute, specific.c_str()) == 0) {
        paths.push_back(specific);
    } else {
        paths.push_back(useCase);
    }
    paths.insert(paths.end(), devicePaths.begin(), devicePaths.end());
    LOG(DEBUG) << __func__ << ": " << (isInput ? "input" : "output") << " " << stream << ": "
               << ::android::base::Join(paths, ", ");
    mActivePaths[stream] = std::move(paths);
    updateLocked();
}

void Router::setVoice(const std::vector<AudioDevice>& outputs,
                      const std::vector<AudioDevice>& inputs) {
    std::lock_guard l(mLock);
    if (mRoute == nullptr) return;
    std::string combined, unused;
    std::vector<std::string> outputPaths = devicePathsLocked(outputs, &combined);
    std::vector<std::string> inputPaths = devicePathsLocked(inputs, &unused);
    // The device-less path routes the call to the speaker amplifier
    constexpr char kUseCase[] = "voicemmode1-call";
    std::vector<std::string> paths;
    if (const std::string specific = std::string(kUseCase) + " " + combined;
        !combined.empty() && audio_route_supports_path(mRoute, specific.c_str()) == 0) {
        paths.push_back(specific);
    } else {
        paths.push_back(kUseCase);
    }
    paths.insert(paths.end(), outputPaths.begin(), outputPaths.end());
    paths.insert(paths.end(), inputPaths.begin(), inputPaths.end());
    LOG(INFO) << __func__ << ": " << ::android::base::Join(paths, ", ");
    // Read when the DSP voice path (re)starts on these devices
    if (mMixer != nullptr) setCtl(mMixer, kVoiceTxTopology, kVoiceTxTopologyNone);
    mActivePaths[&kVoiceKey] = std::move(paths);
    updateLocked();
}

void Router::clearVoice() {
    clear(&kVoiceKey);
}

void Router::setVoiceMute(bool mute) {
    std::lock_guard l(mLock);
    mVoiceMute = mute;
    applyVoiceControlsLocked();
}

void Router::setVoiceVolume(float volume) {
    std::lock_guard l(mLock);
    mVoiceVolume = std::clamp(volume, 0.0f, 1.0f);
    applyVoiceControlsLocked();
}

void Router::applyVoiceControlsLocked() {
    if (mMixer == nullptr) return;
    // Switch on = sound passes
    setCtl(mMixer, kVoiceUplinkSwitch, mVoiceMute ? 0 : 1);
    // Only while a call is routed: the same gains serve media otherwise, and
    // the next reset restores their defaults
    if (mActivePaths.count(&kVoiceKey) == 0) return;
    const float attenuationDb = (1.0f - mVoiceVolume) * kVoiceVolumeRangeDb;
    for (const auto& ctl : kVoiceGainCtls) {
        setCtl(mMixer, ctl.name,
               ctl.zeroDb - static_cast<int>(std::lround(attenuationDb * ctl.stepsPerDb)));
    }
    LOG(DEBUG) << __func__ << ": mute " << mVoiceMute << ", -" << attenuationDb << " dB";
}

void Router::clear(const void* stream) {
    std::lock_guard l(mLock);
    if (mRoute == nullptr || mActivePaths.erase(stream) == 0) return;
    LOG(DEBUG) << __func__ << ": " << stream;
    updateLocked();
}

void Router::updateLocked() {
    // Rebuild the mixer state from the defaults and all running streams.
    audio_route_reset(mRoute);
    for (const auto& [stream, paths] : mActivePaths) {
        for (const auto& path : paths) {
            if (audio_route_apply_path(mRoute, path.c_str()) != 0) {
                LOG(ERROR) << __func__ << ": failed to apply path \"" << path << "\"";
            }
        }
    }
    audio_route_update_mixer(mRoute);
    applyVoiceControlsLocked();
}

}  // namespace aidl::android::hardware::audio::core::ml
