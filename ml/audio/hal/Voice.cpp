/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "AHAL_MlVoice"

#include <errno.h>
#include <string.h>
#include <sys/ioctl.h>

#include <android-base/logging.h>
#include <sound/asound.h>
#include <tinyalsa/asoundlib.h>

#include "StreamMl.h"
#include "Voice.h"

namespace aidl::android::hardware::audio::core::ml {

namespace {

// PCM device of the VoiceMMode1 front end (voicemmode1-dai-link in the DT)
constexpr unsigned int kVoiceDevice = 3;

struct pcm* openVoicePcm(unsigned int flags) {
    // The only configuration q6voice-dai offers
    struct pcm_config config = {
            .channels = 1,
            .rate = 8000,
            .period_size = 1024,
            .period_count = 2,
            .format = PCM_FORMAT_S16_LE,
    };
    const char* dir = (flags & PCM_IN) ? "capture" : "playback";
    // Opening the PCM starts the voice path on the DSP (q6voice-dai startup)
    struct pcm* pcm = pcm_open(kAlsaCard, kVoiceDevice, flags, &config);
    if (pcm == nullptr || !pcm_is_ready(pcm)) {
        LOG(ERROR) << __func__ << ": open " << dir << ": "
                   << (pcm ? pcm_get_error(pcm) : "no memory");
        if (pcm) pcm_close(pcm);
        return nullptr;
    }

    // Starting it starts the AFE ports routed to the voice path. There is no
    // buffer: an empty playback stream may only start, and keeps running,
    // with stop_threshold >= boundary (snd_pcm_playback_data()). Silence fill
    // would write to the missing buffer. tinyalsa can't set the 64-bit
    // boundary, so set the sw params on the fd.
    int fd = pcm_get_file_descriptor(pcm);
    struct snd_pcm_sw_params sw = {};
    sw.tstamp_mode = SNDRV_PCM_TSTAMP_ENABLE;
    sw.period_step = 1;
    sw.avail_min = 1;
    sw.start_threshold = 1;
    sw.stop_threshold = config.period_size * config.period_count;
    // The first call reports the boundary
    if (ioctl(fd, SNDRV_PCM_IOCTL_SW_PARAMS, &sw) == 0) {
        sw.stop_threshold = sw.boundary;
        if (ioctl(fd, SNDRV_PCM_IOCTL_SW_PARAMS, &sw) == 0 &&
            ioctl(fd, SNDRV_PCM_IOCTL_PREPARE) == 0 && ioctl(fd, SNDRV_PCM_IOCTL_START) == 0) {
            return pcm;
        }
    }
    PLOG(ERROR) << __func__ << ": start " << dir;
    pcm_close(pcm);
    return nullptr;
}

}  // namespace

VoiceSession& VoiceSession::getInstance() {
    static VoiceSession instance;
    return instance;
}

void VoiceSession::start() {
    std::lock_guard l(mLock);
    if (mPlayback && mCapture) return;
    // q6voice starts the session once both directions are open
    if (!mPlayback) mPlayback = openVoicePcm(PCM_OUT);
    if (!mCapture) mCapture = openVoicePcm(PCM_IN);
    LOG(INFO) << __func__ << ": voice call audio "
              << (mPlayback && mCapture ? "running" : "failed to start");
}

void VoiceSession::stop() {
    std::lock_guard l(mLock);
    if (!mPlayback && !mCapture) return;
    if (mPlayback) pcm_close(mPlayback);
    if (mCapture) pcm_close(mCapture);
    mPlayback = mCapture = nullptr;
    LOG(INFO) << __func__ << ": voice call audio stopped";
}

}  // namespace aidl::android::hardware::audio::core::ml
