/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "AHAL_MlStream"

#include <android-base/logging.h>
#include <error/expected_utils.h>

#include "Router.h"
#include "StreamMl.h"

using aidl::android::hardware::audio::common::SinkMetadata;
using aidl::android::hardware::audio::common::SourceMetadata;
using aidl::android::media::audio::common::AudioOffloadInfo;
using aidl::android::media::audio::common::MicrophoneInfo;

namespace aidl::android::hardware::audio::core::ml {

StreamMl::StreamMl(StreamContext* context, const Metadata& metadata)
    : StreamAlsa(context, metadata, 3 /*readWriteRetries*/) {}

StreamMl::~StreamMl() {
    cleanupWorker();
    Router::getInstance().clear(this);
}

StreamMl::ConnectedDevices StreamMl::connectedDevices() {
    std::lock_guard l(mLock);
    return mDevices;
}

ndk::ScopedAStatus StreamMl::setConnectedDevices(const ConnectedDevices& devices) {
    RETURN_STATUS_IF_ERROR(StreamAlsa::setConnectedDevices(devices));
    bool changed;
    {
        std::lock_guard l(mLock);
        changed = mDevices != devices;
        mDevices = devices;
    }
    // A running stream is re-routed by its worker thread (see transfer()).
    if (changed && mRunning) mRerouteNeeded = true;
    return ndk::ScopedAStatus::ok();
}

::android::status_t StreamMl::transfer(void* buffer, size_t frameCount, size_t* actualFrameCount,
                                       int32_t* latencyMs) {
    if (mRerouteNeeded.exchange(false)) {
        // Like the stock HAL's device switch: the DSP does not follow a back
        // end change under a running ASM session (it stalls and glink runs
        // out of intents), so close the PCM, route, and open it again.
        StreamAlsa::standby();
        Router::getInstance().setActive(this, mIsInput, connectedDevices());
        if (::android::status_t status = StreamAlsa::start(); status != ::android::OK) {
            LOG(ERROR) << __func__ << ": failed to reopen the PCM after re-routing";
            return status;
        }
    }
    return StreamAlsa::transfer(buffer, frameCount, actualFrameCount, latencyMs);
}

::android::status_t StreamMl::start() {
    if (!mRunning) {
        // DAPM powers the path when the PCM opens, so route first.
        Router::getInstance().setActive(this, mIsInput, connectedDevices());
        mRunning = true;
    }
    if (::android::status_t status = StreamAlsa::start(); status != ::android::OK) {
        standby();
        return status;
    }
    return ::android::OK;
}

::android::status_t StreamMl::standby() {
    mRerouteNeeded = false;
    StreamAlsa::standby();
    if (mRunning.exchange(false)) Router::getInstance().clear(this);
    return ::android::OK;
}

void StreamMl::shutdown() {
    StreamAlsa::shutdown();
    if (mRunning.exchange(false)) Router::getInstance().clear(this);
}

std::vector<alsa::DeviceProfile> StreamMl::getDeviceProfiles() {
    return {alsa::DeviceProfile{.card = kAlsaCard,
                                .device = mIsInput ? kAlsaCaptureDevice : kAlsaPlaybackDevice,
                                .direction = mIsInput ? PCM_IN : PCM_OUT,
                                .isExternal = false}};
}

StreamInMl::StreamInMl(StreamContext&& context, const SinkMetadata& sinkMetadata,
                       const std::vector<MicrophoneInfo>& microphones)
    : StreamIn(std::move(context), microphones), StreamMl(&mContextInstance, sinkMetadata) {}

StreamOutMl::StreamOutMl(StreamContext&& context, const SourceMetadata& sourceMetadata,
                         const std::optional<AudioOffloadInfo>& offloadInfo)
    : StreamOut(std::move(context), offloadInfo), StreamMl(&mContextInstance, sourceMetadata) {}

}  // namespace aidl::android::hardware::audio::core::ml
