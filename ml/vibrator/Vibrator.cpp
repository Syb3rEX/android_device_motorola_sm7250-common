/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "vibrator-ml"

#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <optional>
#include <thread>

#include <android-base/logging.h>

#include "Vibrator.h"

using ::android::base::unique_fd;

namespace aidl::android::hardware::vibrator {

namespace {

// ff_replay.length is 16 bits wide, and 0 would mean "forever"
constexpr int32_t kMaxEffectMs = 0xffff;

ndk::ScopedAStatus unsupported() {
    return ndk::ScopedAStatus::fromExceptionCode(EX_UNSUPPORTED_OPERATION);
}

uint16_t gainForStrength(EffectStrength strength) {
    switch (strength) {
        case EffectStrength::LIGHT:
            return 0x7fff;
        case EffectStrength::MEDIUM:
            return 0xbfff;
        default:
            return 0xffff;
    }
}

}  // namespace

Vibrator::Vibrator(const std::string& inputName) : mInputName(inputName) {
    std::lock_guard l(mLock);
    openLocked();
}

bool Vibrator::openLocked() {
    if (mFd >= 0) return true;

    std::unique_ptr<DIR, decltype(&closedir)> dir(opendir("/dev/input"), closedir);
    if (!dir) {
        PLOG(ERROR) << "open /dev/input";
        return false;
    }
    while (dirent* de = readdir(dir.get())) {
        if (strncmp(de->d_name, "event", 5)) continue;
        std::string path = std::string("/dev/input/") + de->d_name;
        unique_fd fd(TEMP_FAILURE_RETRY(open(path.c_str(), O_RDWR | O_CLOEXEC)));
        if (fd < 0) continue;
        char name[64] = {};
        if (ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name) < 0 || mInputName != name) continue;
        LOG(INFO) << "using " << path << " (" << name << ")";
        mFd = std::move(fd);
        mEffectId = -1;
        return true;
    }
    LOG(ERROR) << mInputName << " not found";
    return false;
}

bool Vibrator::uploadLocked(int32_t durationMs) {
    ff_effect effect = {};
    effect.type = FF_RUMBLE;
    effect.id = mEffectId;
    effect.replay.length = std::clamp(durationMs, 1, kMaxEffectMs);
    effect.u.rumble.strong_magnitude = 0xffff;
    if (ioctl(mFd, EVIOCSFF, &effect) < 0) {
        PLOG(ERROR) << "upload effect";
        return false;
    }
    mEffectId = effect.id;
    return true;
}

bool Vibrator::writeLocked(uint16_t code, int32_t value) {
    input_event ev = {};
    ev.type = EV_FF;
    ev.code = code;
    ev.value = value;
    if (TEMP_FAILURE_RETRY(write(mFd, &ev, sizeof(ev))) != sizeof(ev)) {
        PLOG(ERROR) << "write FF event " << code;
        return false;
    }
    return true;
}

ndk::ScopedAStatus Vibrator::play(std::vector<int32_t> pattern, uint16_t gain,
                                  const std::shared_ptr<IVibratorCallback>& callback) {
    uint64_t generation;
    {
        std::lock_guard l(mLock);
        if (!openLocked() || !writeLocked(FF_GAIN, gain)) {
            return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_STATE);
        }
        generation = ++mGeneration;
    }

    // The service lives as long as the process, so the thread may keep "this"
    std::thread([this, pattern = std::move(pattern), generation, callback] {
        bool on = true;
        for (int32_t left : pattern) {
            while (left > 0) {
                // Effects longer than an effect can be are played in chunks
                int32_t chunk = on ? std::min(left, kMaxEffectMs) : left;
                {
                    std::lock_guard l(mLock);
                    if (mGeneration != generation) return;
                    if (on && !(uploadLocked(chunk) && writeLocked(mEffectId, 1))) return;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(chunk));
                left -= chunk;
            }
            on = !on;
        }
        {
            std::lock_guard l(mLock);
            if (mGeneration != generation) return;
        }
        if (callback) callback->onComplete();
    }).detach();
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Vibrator::getCapabilities(int32_t* _aidl_return) {
    *_aidl_return = IVibrator::CAP_ON_CALLBACK | IVibrator::CAP_PERFORM_CALLBACK |
                    IVibrator::CAP_AMPLITUDE_CONTROL;
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Vibrator::off() {
    std::lock_guard l(mLock);
    ++mGeneration;
    if (mFd >= 0 && mEffectId >= 0) writeLocked(mEffectId, 0);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Vibrator::on(int32_t timeoutMs,
                                const std::shared_ptr<IVibratorCallback>& callback) {
    if (timeoutMs <= 0) return off();
    uint16_t gain;
    {
        std::lock_guard l(mLock);
        gain = mGain;
    }
    return play({timeoutMs}, gain, callback);
}

ndk::ScopedAStatus Vibrator::perform(Effect effect, EffectStrength strength,
                                     const std::shared_ptr<IVibratorCallback>& callback,
                                     int32_t* _aidl_return) {
    // A continuous drive needs a few cycles to build up, so even a tick lasts
    // a little longer than on a waveform player
    std::vector<int32_t> pattern;
    switch (effect) {
        case Effect::TICK:
            pattern = {12};
            break;
        case Effect::CLICK:
            pattern = {20};
            break;
        case Effect::HEAVY_CLICK:
            pattern = {30};
            break;
        case Effect::DOUBLE_CLICK:
            pattern = {20, 100, 20};
            break;
        default:
            return unsupported();
    }
    int32_t total = 0;
    for (int32_t ms : pattern) total += ms;
    *_aidl_return = total;
    return play(std::move(pattern), gainForStrength(strength), callback);
}

ndk::ScopedAStatus Vibrator::performVendorEffect(const VendorEffect&,
                                                 const std::shared_ptr<IVibratorCallback>&) {
    return unsupported();
}

ndk::ScopedAStatus Vibrator::getSupportedEffects(std::vector<Effect>* _aidl_return) {
    *_aidl_return = {Effect::TICK, Effect::CLICK, Effect::HEAVY_CLICK, Effect::DOUBLE_CLICK};
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Vibrator::setAmplitude(float amplitude) {
    if (!(amplitude > 0.0f && amplitude <= 1.0f)) {
        return ndk::ScopedAStatus::fromExceptionCode(EX_ILLEGAL_ARGUMENT);
    }
    std::lock_guard l(mLock);
    mGain = std::lround(amplitude * 0xffff);
    // Takes effect at once, also on a running vibration
    if (mFd >= 0) writeLocked(FF_GAIN, mGain);
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Vibrator::setExternalControl(bool) {
    return unsupported();
}

ndk::ScopedAStatus Vibrator::getCompositionDelayMax(int32_t*) {
    return unsupported();
}

ndk::ScopedAStatus Vibrator::getCompositionSizeMax(int32_t*) {
    return unsupported();
}

ndk::ScopedAStatus Vibrator::getSupportedPrimitives(std::vector<CompositePrimitive>*) {
    return unsupported();
}

ndk::ScopedAStatus Vibrator::getPrimitiveDuration(CompositePrimitive, int32_t*) {
    return unsupported();
}

ndk::ScopedAStatus Vibrator::compose(const std::vector<CompositeEffect>&,
                                     const std::shared_ptr<IVibratorCallback>&) {
    return unsupported();
}

ndk::ScopedAStatus Vibrator::getSupportedAlwaysOnEffects(std::vector<Effect>*) {
    return unsupported();
}

ndk::ScopedAStatus Vibrator::alwaysOnEnable(int32_t, Effect, EffectStrength) {
    return unsupported();
}

ndk::ScopedAStatus Vibrator::alwaysOnDisable(int32_t) {
    return unsupported();
}

ndk::ScopedAStatus Vibrator::getResonantFrequency(float*) {
    return unsupported();
}

ndk::ScopedAStatus Vibrator::getQFactor(float*) {
    return unsupported();
}

ndk::ScopedAStatus Vibrator::getFrequencyResolution(float*) {
    return unsupported();
}

ndk::ScopedAStatus Vibrator::getFrequencyMinimum(float*) {
    return unsupported();
}

ndk::ScopedAStatus Vibrator::getBandwidthAmplitudeMap(std::vector<float>*) {
    return unsupported();
}

ndk::ScopedAStatus Vibrator::getPwlePrimitiveDurationMax(int32_t*) {
    return unsupported();
}

ndk::ScopedAStatus Vibrator::getPwleCompositionSizeMax(int32_t*) {
    return unsupported();
}

ndk::ScopedAStatus Vibrator::getSupportedBraking(std::vector<Braking>*) {
    return unsupported();
}

ndk::ScopedAStatus Vibrator::composePwle(const std::vector<PrimitivePwle>&,
                                         const std::shared_ptr<IVibratorCallback>&) {
    return unsupported();
}

ndk::ScopedAStatus Vibrator::getFrequencyToOutputAccelerationMap(
        std::vector<FrequencyAccelerationMapEntry>*) {
    return unsupported();
}

ndk::ScopedAStatus Vibrator::getPwleV2PrimitiveDurationMaxMillis(int32_t*) {
    return unsupported();
}

ndk::ScopedAStatus Vibrator::getPwleV2PrimitiveDurationMinMillis(int32_t*) {
    return unsupported();
}

ndk::ScopedAStatus Vibrator::getPwleV2CompositionSizeMax(int32_t*) {
    return unsupported();
}

ndk::ScopedAStatus Vibrator::composePwleV2(const CompositePwleV2&,
                                           const std::shared_ptr<IVibratorCallback>&) {
    return unsupported();
}

}  // namespace aidl::android::hardware::vibrator
