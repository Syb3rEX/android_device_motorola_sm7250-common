/*
 * Copyright (C) 2022 The Android Open Source Project
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 *
 * Based on Telephony of hardware/interfaces/audio/aidl/default.
 */

#pragma once

#include <vector>

#include <aidl/android/hardware/audio/core/BnTelephony.h>

namespace aidl::android::hardware::audio::core::ml {

// The default ITelephony, which also applies the voice call volume.
class TelephonyMl final : public BnTelephony {
  public:
    TelephonyMl();

  private:
    ndk::ScopedAStatus getSupportedAudioModes(
            std::vector<::aidl::android::media::audio::common::AudioMode>* _aidl_return) override;
    ndk::ScopedAStatus switchAudioMode(
            ::aidl::android::media::audio::common::AudioMode in_mode) override;
    ndk::ScopedAStatus setTelecomConfig(const TelecomConfig& in_config,
                                        TelecomConfig* _aidl_return) override;

    const std::vector<::aidl::android::media::audio::common::AudioMode> mSupportedAudioModes = {
            ::aidl::android::media::audio::common::AudioMode::NORMAL,
            ::aidl::android::media::audio::common::AudioMode::RINGTONE,
            ::aidl::android::media::audio::common::AudioMode::IN_CALL,
            ::aidl::android::media::audio::common::AudioMode::IN_COMMUNICATION,
    };
    TelecomConfig mTelecomConfig;
};

}  // namespace aidl::android::hardware::audio::core::ml
