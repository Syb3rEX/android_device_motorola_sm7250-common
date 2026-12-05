/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <map>
#include <mutex>
#include <string>
#include <vector>

#include <android-base/thread_annotations.h>
#include <aidl/android/media/audio/common/AudioDevice.h>

struct audio_route;
struct mixer;

namespace aidl::android::hardware::audio::core::ml {

// Applies the paths of /vendor/etc/mixer_paths.xml for the running streams.
// Path names follow the stock Qualcomm HAL: a use case path
// ("deep-buffer-playback", "audio-record"), optionally suffixed with the
// device name, plus the device path ("speaker", "handset", "handset-mic", ...).
class Router {
  public:
    static Router& getInstance();

    // A stream started, or its devices changed while it runs.
    void setActive(const void* stream, bool isInput,
                   const std::vector<::aidl::android::media::audio::common::AudioDevice>& devices);
    // A stream went to standby or is gone.
    void clear(const void* stream);

    // A modem voice call: route it to the output devices and from the
    // microphones ("voicemmode1-call <device>" plus the device paths).
    void setVoice(const std::vector<::aidl::android::media::audio::common::AudioDevice>& outputs,
                  const std::vector<::aidl::android::media::audio::common::AudioDevice>& inputs);
    void clearVoice();

    // In-call controls, kept across route changes: uplink mute
    // (VoiceMMode1 Capture Switch) and the downlink volume, applied as RX
    // macro digital gain while a call is routed (q6voice has no volume).
    void setVoiceMute(bool mute);
    void setVoiceVolume(float volume);

  private:
    Router();

    void updateLocked() REQUIRES(mLock);
    void applyVoiceControlsLocked() REQUIRES(mLock);
    std::vector<std::string> devicePathsLocked(
            const std::vector<::aidl::android::media::audio::common::AudioDevice>& devices,
            std::string* combined) REQUIRES(mLock);

    std::mutex mLock;
    struct audio_route* mRoute GUARDED_BY(mLock) = nullptr;
    std::map<const void*, std::vector<std::string>> mActivePaths GUARDED_BY(mLock);
    struct mixer* mMixer GUARDED_BY(mLock) = nullptr;
    bool mVoiceMute GUARDED_BY(mLock) = false;
    float mVoiceVolume GUARDED_BY(mLock) = 1.0f;
};

}  // namespace aidl::android::hardware::audio::core::ml
