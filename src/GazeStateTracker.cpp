#include "GazeStateTracker.h"

#include <algorithm>

GazeStateTracker::GazeStateTracker(std::uint64_t requiredHoldMs, int confirmFrames)
    : requiredHoldMs_(requiredHoldMs)
    , confirmFrames_(confirmFrames > 0 ? confirmFrames : 1)
{
}

TrackStatus GazeStateTracker::update(GazeZone currentZone, bool eyeValid, std::uint64_t nowMs,
                                     bool reliable)
{
    // 本帧与上一帧的时间差（用于"冻结计时"）
    const std::uint64_t dt = (hasLastNow_ && nowMs > lastNowMs_) ? (nowMs - lastNowMs_) : 0;
    lastNowMs_  = nowMs;
    hasLastNow_ = true;

    // ---- 1) 丢眼：没检测到眼睛/脸（超过保持窗口）----
    if (!eyeValid) {
        lastZone_       = GazeZone::NONE;
        currentZone_    = GazeZone::NONE;
        sameFrames_     = 0;
        gazeStartMs_    = nowMs;
        progress_       = 0.0;
        confirmedShown_ = false;
        return TrackStatus::LOST_EYE;
    }

    // ---- 2) 保持值（degraded）：冻结判定 ----
    // 把计时起点往后推 dt，等价于"停留计时暂停"；不换格、不推进、不确认。
    if (!reliable) {
        gazeStartMs_ += dt;
        return (currentZone == GazeZone::NONE) ? TrackStatus::IDLE : TrackStatus::GAZING;
    }

    // ---- 3) 待机区：视线在正中央，不选格 ----
    if (currentZone == GazeZone::NONE) {
        lastZone_       = GazeZone::NONE;
        currentZone_    = GazeZone::NONE;
        sameFrames_     = 0;
        gazeStartMs_    = nowMs;
        progress_       = 0.0;
        confirmedShown_ = false;
        return TrackStatus::IDLE;
    }

    // ---- 3) 换格了：重新计时 ----
    if (currentZone != lastZone_) {
        lastZone_       = currentZone;
        currentZone_    = currentZone;
        sameFrames_     = 1;
        gazeStartMs_    = nowMs;
        progress_       = 0.0;
        confirmedShown_ = false;
        return TrackStatus::GAZING;
    }

    // ---- 4) 还在同一格：累计帧数 + 累计时间 ----
    ++sameFrames_;
    currentZone_ = currentZone;

    const std::uint64_t elapsed = (nowMs > gazeStartMs_) ? (nowMs - gazeStartMs_) : 0;
    progress_ = (requiredHoldMs_ > 0)
              ? std::min(1.0, static_cast<double>(elapsed) / static_cast<double>(requiredHoldMs_))
              : 1.0;

    // 防抖第一道：连续帧不够，不认
    if (sameFrames_ < confirmFrames_)
        return TrackStatus::GAZING;

    // 防抖第二道：停留时间不够，不认
    if (elapsed < requiredHoldMs_)
        return TrackStatus::GAZING;

    // 同一格只报一次"确认"，避免按住不放连续触发
    if (confirmedShown_)
        return TrackStatus::GAZING;

    confirmedShown_ = true;
    confirmedZone_  = currentZone;
    progress_       = 1.0;
    return TrackStatus::SELECT_CONFIRMED;
}

GazeZone GazeStateTracker::getConfirmedZone() const
{
    return confirmedShown_ ? confirmedZone_ : GazeZone::NONE;
}

GazeZone GazeStateTracker::getCurrentZone() const
{
    return currentZone_;
}

double GazeStateTracker::holdProgress() const
{
    return progress_;
}

void GazeStateTracker::reset()
{
    lastZone_       = GazeZone::NONE;
    currentZone_    = GazeZone::NONE;
    confirmedZone_  = GazeZone::NONE;
    gazeStartMs_    = 0;
    sameFrames_     = 0;
    progress_       = 0.0;
    confirmedShown_ = false;
    lastNowMs_      = 0;
    hasLastNow_     = false;
}

void GazeStateTracker::setRequiredHoldMs(std::uint64_t ms)
{
    requiredHoldMs_ = ms;
}

void GazeStateTracker::setConfirmFrames(int n)
{
    confirmFrames_ = (n > 0) ? n : 1;
}
