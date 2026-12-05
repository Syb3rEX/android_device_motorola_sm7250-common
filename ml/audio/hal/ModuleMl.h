/*
 * Copyright (C) 2023 The Android Open Source Project
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 *
 * Based on ModulePrimary of hardware/interfaces/audio/aidl/default.
 */

#pragma once

#include <core-impl/Module.h>

namespace aidl::android::hardware::audio::core::ml {

// The "default" (primary) module: speaker, earpiece, wired headset and the
// built-in microphones on the mainline sound card.
class ModuleMl final : public Module {
  public:
    explicit ModuleMl(std::unique_ptr<Configuration>&& config)
        : Module(Type::DEFAULT, std::move(config)) {}

    ndk::ScopedAStatus setAudioPatch(const AudioPatch& in_requested,
                                     AudioPatch* _aidl_return) override;
    ndk::ScopedAStatus resetAudioPatch(int32_t in_patchId) override;
    ndk::ScopedAStatus setMicMute(bool in_mute) override;
    ndk::ScopedAStatus updateAudioMode(
            ::aidl::android::media::audio::common::AudioMode in_mode) override;

  protected:
    int32_t getNominalLatencyMs(
            const ::aidl::android::media::audio::common::AudioPortConfig& portConfig) override;
    ndk::ScopedAStatus calculateBufferSizeFrames(
            const ::aidl::android::media::audio::common::AudioFormatDescription& format,
            const ::aidl::android::media::audio::common::AudioIoFlags& flags, int32_t latencyMs,
            int32_t sampleRateHz, int32_t* bufferSizeFrames) override;
    ndk::ScopedAStatus getTelephony(std::shared_ptr<ITelephony>* _aidl_return) override;

    ndk::ScopedAStatus createInputStream(
            StreamContext&& context,
            const ::aidl::android::hardware::audio::common::SinkMetadata& sinkMetadata,
            const std::vector<::aidl::android::media::audio::common::MicrophoneInfo>& microphones,
            std::shared_ptr<StreamIn>* result) override;
    ndk::ScopedAStatus createOutputStream(
            StreamContext&& context,
            const ::aidl::android::hardware::audio::common::SourceMetadata& sourceMetadata,
            const std::optional<::aidl::android::media::audio::common::AudioOffloadInfo>&
                    offloadInfo,
            std::shared_ptr<StreamOut>* result) override;

  private:
    // Starts, reroutes or stops the modem voice call audio: a call runs
    // while the mode is IN_CALL, on the devices the primary output is routed
    // to (the policy's call routing for a primary module without telephony
    // devices), with the matching microphone.
    void updateVoice();

    ::aidl::android::media::audio::common::AudioMode mMode =
            ::aidl::android::media::audio::common::AudioMode::NORMAL;

    ChildInterface<ITelephony> mTelephony;
};

}  // namespace aidl::android::hardware::audio::core::ml
