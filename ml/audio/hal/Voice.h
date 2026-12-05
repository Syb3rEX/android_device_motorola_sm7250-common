/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <mutex>

#include <android-base/thread_annotations.h>

struct pcm;

namespace aidl::android::hardware::audio::core::ml {

// The modem voice call on the DSP (q6voice, VoiceMMode1 front end). The
// session runs while its PCM is open and started in both directions; no
// audio data passes through the AP, so the PCM is hostless.
class VoiceSession {
  public:
    static VoiceSession& getInstance();

    // Start, or keep running; the voice paths must be routed first.
    void start();
    void stop();

  private:
    VoiceSession() = default;

    std::mutex mLock;
    struct pcm* mPlayback GUARDED_BY(mLock) = nullptr;
    struct pcm* mCapture GUARDED_BY(mLock) = nullptr;
};

}  // namespace aidl::android::hardware::audio::core::ml
