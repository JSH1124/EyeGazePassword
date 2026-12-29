// ============================================================================
//  GazeStateTracker.h —— 注视状态跟踪（时序抽象，老师 docx 里"最关键"的一环）
// ----------------------------------------------------------------------------
//  它把"跳动的注视点"变成"确认选中密码符号"。
//
//  数据抽象（private）：上一帧分区、注视起始时间戳、停留阈值、连续帧计数、
//      当前进度 —— 这些时序脏数据外部一概看不到，也不用自己维护。
//  行为抽象（public）：喂一个分区 + 一个时间戳，拿回一个状态。
//      上层永远不需要写 "记时间 / 算差值 / 数连续帧 / 防抖" 这些逻辑。
//
//  关于接口签名的一处必要偏离：
//      老师 docx 写的是 update(GazeZone, uint64_t)，但 TrackStatus 里含
//      LOST_EYE（丢眼）和 IDLE（待机）两个不同状态，而两者都只能映射成
//      GazeZone::NONE —— 一个 GazeZone 参数无法区分它们。所以这里补一个
//      bool eyeValid 参数，才能产生 LOST_EYE。这一点写进报告的"设计权衡"。
// ============================================================================
#pragma once

#include <cstdint>
#include "GazeTypes.h"

class GazeStateTracker
{
public:
    explicit GazeStateTracker(std::uint64_t requiredHoldMs = 600, int confirmFrames = 3);

    // ---- 行为抽象：喂入本帧结果，返回跟踪状态 ----
    // reliable = false 表示这一帧的注视点是"丢检保持值"，可信度不足：
    //   此时只冻结停留计时（不换格、不推进、不确认），
    //   这样眨眼/揉眼不会凭空完成一次选中。
    TrackStatus update(GazeZone currentZone, bool eyeValid, std::uint64_t nowMs,
                       bool reliable = true);

    // 本次确认选中的分区（只在返回 SELECT_CONFIRMED 的当帧有效，其余返回 NONE）
    GazeZone getConfirmedZone() const;
    // 当前正在注视的分区（还没确认也返回，供 UI 高亮）
    GazeZone getCurrentZone() const;
    // 当前这格的停留进度 0.0 ~ 1.0（供 UI 画进度条）
    double   holdProgress() const;

    void reset();

    // ---- 高层参数调节（不是算法细节）----
    void setRequiredHoldMs(std::uint64_t ms);
    void setConfirmFrames(int n);
    std::uint64_t requiredHoldMs() const { return requiredHoldMs_; }

private:
    // ---- 内部时序数据，外部不可见 ----
    GazeZone  lastZone_       = GazeZone::NONE;
    GazeZone  currentZone_    = GazeZone::NONE;
    GazeZone  confirmedZone_  = GazeZone::NONE;
    std::uint64_t gazeStartMs_ = 0;
    std::uint64_t requiredHoldMs_;
    int       sameFrames_     = 0;   // 连续落在同一格的帧数
    int       confirmFrames_;
    double    progress_       = 0.0;
    bool      confirmedShown_ = false;  // 本格是否已经报过 SELECT_CONFIRMED
    std::uint64_t lastNowMs_  = 0;      // 上一帧时间戳（算 dt 用于"冻结计时"）
    bool      hasLastNow_     = false;  // 不能用 lastNowMs_==0 当"没有上一帧"——首帧时间戳就是 0
};
