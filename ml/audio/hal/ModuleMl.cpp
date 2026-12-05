/*
 * Copyright (C) 2023 The Android Open Source Project
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 *
 * Based on ModulePrimary of hardware/interfaces/audio/aidl/default.
 */

#define LOG_TAG "AHAL_ModuleMl"

#include <algorithm>

#include <android-base/logging.h>
#include <cutils/properties.h>
#include <error/expected_utils.h>

#include "ModuleMl.h"
#include "Router.h"
#include "StreamMl.h"
#include "TelephonyMl.h"
#include "Voice.h"

using aidl::android::hardware::audio::common::SinkMetadata;
using aidl::android::media::audio::common::AudioDevice;
using aidl::android::media::audio::common::AudioDeviceType;
using aidl::android::media::audio::common::AudioFormatDescription;
using aidl::android::media::audio::common::AudioFormatType;
using aidl::android::media::audio::common::AudioMode;
using aidl::android::media::audio::common::AudioPortExt;
using aidl::android::media::audio::common::AudioIoFlags;
using aidl::android::media::audio::common::AudioPortConfig;
using aidl::android::hardware::audio::common::SourceMetadata;
using aidl::android::media::audio::common::AudioOffloadInfo;
using aidl::android::media::audio::common::MicrophoneInfo;

namespace aidl::android::hardware::audio::core::ml {

int32_t ModuleMl::getNominalLatencyMs(const AudioPortConfig&) {
    // Four 10 ms periods at 48 kHz, the smallest buffer q6asm-dai takes with
    // the default period count.
    static constexpr int32_t kLatencyMs = 40;
    return kLatencyMs;
}

ndk::ScopedAStatus ModuleMl::calculateBufferSizeFrames(const AudioFormatDescription& format,
                                                       const AudioIoFlags& flags,
                                                       int32_t latencyMs, int32_t sampleRateHz,
                                                       int32_t* bufferSizeFrames) {
    RETURN_STATUS_IF_ERROR(
            Module::calculateBufferSizeFrames(format, flags, latencyMs, sampleRateHz,
                                              bufferSizeFrames));
    if (format.type != AudioFormatType::PCM) return ndk::ScopedAStatus::ok();
    // alsa_utils splits the buffer into this many periods for built-in devices;
    // each period must be a multiple of the q6asm-dai step, or the driver
    // rounds it up and the start/stop thresholds no longer fit (instant XRUN).
    int32_t periodCount = property_get_int32("ro.hardware.audio.tinyalsa.period_count", 4);
    if (periodCount <= 0) periodCount = 4;
    const int32_t step = kQ6AsmFrameStep * periodCount;
    *bufferSizeFrames = (*bufferSizeFrames + step - 1) / step * step;
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus ModuleMl::getTelephony(std::shared_ptr<ITelephony>* _aidl_return) {
    if (!mTelephony) {
        mTelephony = ndk::SharedRefBase::make<TelephonyMl>();
    }
    *_aidl_return = mTelephony.getInstance();
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus ModuleMl::setAudioPatch(const AudioPatch& in_requested,
                                           AudioPatch* _aidl_return) {
    RETURN_STATUS_IF_ERROR(Module::setAudioPatch(in_requested, _aidl_return));
    updateVoice();
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus ModuleMl::updateAudioMode(AudioMode in_mode) {
    RETURN_STATUS_IF_ERROR(Module::updateAudioMode(in_mode));
    mMode = in_mode;
    updateVoice();
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus ModuleMl::setMicMute(bool in_mute) {
    RETURN_STATUS_IF_ERROR(Module::setMicMute(in_mute));
    Router::getInstance().setVoiceMute(in_mute);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus ModuleMl::resetAudioPatch(int32_t in_patchId) {
    RETURN_STATUS_IF_ERROR(Module::resetAudioPatch(in_patchId));
    updateVoice();
    return ndk::ScopedAStatus::ok();
}

void ModuleMl::updateVoice() {
    if (mMode != AudioMode::IN_CALL) {
        VoiceSession::getInstance().stop();
        Router::getInstance().clearVoice();
        return;
    }
    std::vector<AudioPatch> patches;
    if (!getAudioPatches(&patches).isOk()) return;
    // The output devices the mix ports (streams) are routed to. The
    // Module::getDevicesFromDevicePortConfigIds() helper would abort on mix
    // port configs, so look them up here.
    const auto& configs = getConfig().portConfigs;
    const auto findConfig = [&configs](int32_t id) {
        return std::find_if(configs.begin(), configs.end(),
                            [id](const auto& c) { return c.id == id; });
    };
    std::vector<AudioDevice> outputs;
    for (const auto& patch : patches) {
        const bool fromMix = std::any_of(
                patch.sourcePortConfigIds.begin(), patch.sourcePortConfigIds.end(),
                [&](int32_t id) {
                    const auto it = findConfig(id);
                    return it != configs.end() && it->ext.getTag() == AudioPortExt::Tag::mix;
                });
        if (!fromMix) continue;
        for (const int32_t id : patch.sinkPortConfigIds) {
            const auto it = findConfig(id);
            if (it == configs.end() || it->ext.getTag() != AudioPortExt::Tag::device) continue;
            const AudioDevice& device = it->ext.get<AudioPortExt::Tag::device>().device;
            if (std::find(outputs.begin(), outputs.end(), device) == outputs.end()) {
                outputs.push_back(device);
            }
        }
    }
    // The microphone that goes with the output, as the stock HAL pairs them
    std::vector<AudioDevice> inputs;
    for (const auto& output : outputs) {
        AudioDevice mic;
        switch (output.type.type) {
            case AudioDeviceType::OUT_SPEAKER:
                mic.type.type = AudioDeviceType::IN_MICROPHONE_BACK;
                break;
            case AudioDeviceType::OUT_HEADSET:
                mic.type.type = AudioDeviceType::IN_HEADSET;
                mic.type.connection = output.type.connection;
                break;
            default:
                mic.type.type = AudioDeviceType::IN_MICROPHONE;
                break;
        }
        if (std::find(inputs.begin(), inputs.end(), mic) == inputs.end()) inputs.push_back(mic);
    }
    if (outputs.empty()) {
        // The policy routes the primary output right after the mode change
        LOG(DEBUG) << __func__ << ": in call, primary output not routed yet";
        return;
    }
    // Route first: the voice front end only starts with back ends routed
    Router::getInstance().setVoice(outputs, inputs);
    VoiceSession::getInstance().start();
}

ndk::ScopedAStatus ModuleMl::createInputStream(StreamContext&& context,
                                               const SinkMetadata& sinkMetadata,
                                               const std::vector<MicrophoneInfo>& microphones,
                                               std::shared_ptr<StreamIn>* result) {
    if (context.isMmap()) {
        LOG(ERROR) << __func__ << ": MMAP is not supported";
        return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
    }
    return createStreamInstance<StreamInMl>(result, std::move(context), sinkMetadata,
                                            microphones);
}

ndk::ScopedAStatus ModuleMl::createOutputStream(StreamContext&& context,
                                                const SourceMetadata& sourceMetadata,
                                                const std::optional<AudioOffloadInfo>& offloadInfo,
                                                std::shared_ptr<StreamOut>* result) {
    if (context.isMmap()) {
        LOG(ERROR) << __func__ << ": MMAP is not supported";
        return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
    }
    return createStreamInstance<StreamOutMl>(result, std::move(context), sourceMetadata,
                                             offloadInfo);
}

}  // namespace aidl::android::hardware::audio::core::ml
