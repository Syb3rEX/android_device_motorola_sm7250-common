/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <atomic>
#include <mutex>
#include <vector>

#include <core-impl/StreamAlsa.h>

namespace aidl::android::hardware::audio::core::ml {

// PCMs of the mainline sm8250-sndcard (dai-link order in the device tree):
// MultiMedia1 plays, MultiMedia2 records.
constexpr int kAlsaCard = 0;
constexpr int kAlsaPlaybackDevice = 0;
constexpr int kAlsaCaptureDevice = 1;
// q6asm-dai steps period and buffer sizes by this many frames at every rate.
constexpr int32_t kQ6AsmFrameStep = 480;

// Direct (blocking) tinyalsa I/O like the USB stream of the default HAL, with
// the mixer paths of the connected devices applied while the stream runs.
class StreamMl : public StreamAlsa {
  public:
    StreamMl(StreamContext* context, const Metadata& metadata);
    ~StreamMl();

    // Methods of 'DriverInterface'.
    ::android::status_t standby() override;
    ::android::status_t start() override;
    ::android::status_t transfer(void* buffer, size_t frameCount, size_t* actualFrameCount,
                                 int32_t* latencyMs) override;
    void shutdown() override;

    // Overridden methods of 'StreamCommonImpl', called on a Binder thread.
    ndk::ScopedAStatus setConnectedDevices(const ConnectedDevices& devices) override;

  protected:
    std::vector<alsa::DeviceProfile> getDeviceProfiles() override;

  private:
    ConnectedDevices connectedDevices();

    std::mutex mLock;
    ConnectedDevices mDevices GUARDED_BY(mLock);
    std::atomic<bool> mRunning = false;
    // Devices changed while running; the worker re-routes before its next transfer.
    std::atomic<bool> mRerouteNeeded = false;
};

class StreamInMl final : public StreamIn, public StreamMl {
  public:
    friend class ndk::SharedRefBase;
    StreamInMl(
            StreamContext&& context,
            const ::aidl::android::hardware::audio::common::SinkMetadata& sinkMetadata,
            const std::vector<::aidl::android::media::audio::common::MicrophoneInfo>& microphones);

  private:
    void onClose(StreamDescriptor::State) override { defaultOnClose(); }
};

class StreamOutMl final : public StreamOut, public StreamMl {
  public:
    friend class ndk::SharedRefBase;
    StreamOutMl(StreamContext&& context,
                const ::aidl::android::hardware::audio::common::SourceMetadata& sourceMetadata,
                const std::optional<::aidl::android::media::audio::common::AudioOffloadInfo>&
                        offloadInfo);

  private:
    void onClose(StreamDescriptor::State) override { defaultOnClose(); }
};

}  // namespace aidl::android::hardware::audio::core::ml
