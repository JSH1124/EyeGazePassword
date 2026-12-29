// ============================================================================
//  GazeTypes.h —— 对外高层抽象数据类型（数据抽象的载体）
// ----------------------------------------------------------------------------
//  设计原则（对照老师 docx 第三节）：
//    * 本文件只定义"高层语义数据"，绝不出现 cv::Mat / 像素坐标 / 阈值 / 时间戳；
//    * 上层业务（EyePassword、App）只依赖这里的类型，不依赖 OpenCV —— 这是
//      "依赖倒置" 的落地：以后换成商用眼动仪，业务代码基本不动；
//    * 原始脏数据（帧、轮廓点、二值阈值、ROI、历史队列）全部关在各实现类的
//      private 里，不出现在任何接口签名上。
// ============================================================================
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// ---------------------------------------------------------------------------
//  GazeZone：注视落在九宫格的哪一格
//    NONE 表示"没有有效分区"，有两种来由：
//      1) 视线停在正中央待机区（发呆，不该选中任何格）
//      2) 没检测到眼睛 / 没检测到脸
//    区分这两种情况由 GazeStateTracker::update() 的第二参数 eyeValid 负责，
//    因为老师 docx 的 TrackStatus 里 IDLE 与 LOST_EYE 是两个不同状态。
// ---------------------------------------------------------------------------
enum class GazeZone
{
    NONE = -1,
    ZONE_0 = 0, ZONE_1, ZONE_2,
    ZONE_3,     ZONE_4, ZONE_5,
    ZONE_6,     ZONE_7, ZONE_8
};

inline int zoneIndex(GazeZone z)
{
    return static_cast<int>(z);
}

inline bool isZone(GazeZone z)
{
    return z >= GazeZone::ZONE_0 && z <= GazeZone::ZONE_8;
}

// 九宫格上的数字标签：ZONE_0 → "1" ... ZONE_8 → "9"
inline int zoneDigit(GazeZone z)
{
    return isZone(z) ? zoneIndex(z) + 1 : 0;
}

inline const char* zoneText(GazeZone z)
{
    static const char* kNames[] = { "1", "2", "3", "4", "5", "6", "7", "8", "9" };
    return isZone(z) ? kNames[zoneIndex(z)] : "-";
}

// ---------------------------------------------------------------------------
//  GazePoint：归一化注视位置，不是像素坐标
//    x ∈ [-1, 1]：-1 最左，+1 最右
//    y ∈ [-1, 1]：-1 最上，+1 最下
//    valid = false 表示本次没有可信的注视点
// ---------------------------------------------------------------------------
struct GazePoint
{
    double x = 0.0;
    double y = 0.0;
    bool   valid = false;
    // degraded = true 表示这是"眼睛短暂丢检后沿用上次值"的保持值。
    // 它仍然可以用来画准星（避免十字乱跳），但**不能**用来确认选中 ——
    // 实测过：眨眼/揉眼期间保持值会把停留计时走完，凭空选出一个格子。
    bool   degraded = false;
};

// ---------------------------------------------------------------------------
//  TrackStatus：时序跟踪状态（GazeStateTracker 的输出）
// ---------------------------------------------------------------------------
enum class TrackStatus
{
    IDLE,              // 空闲：视线在待机区 / 还没稳定
    GAZING,            // 正在注视某格，但还没到确认时间
    SELECT_CONFIRMED,  // 确认选中：停留时间达标，可以当作一次"按键"
    LOST_EYE           // 丢眼：没检测到眼睛或脸
};

inline const char* trackStatusText(TrackStatus s)
{
    switch (s) {
    case TrackStatus::IDLE:             return "IDLE";
    case TrackStatus::GAZING:           return "GAZING";
    case TrackStatus::SELECT_CONFIRMED: return "SELECT_CONFIRMED";
    case TrackStatus::LOST_EYE:         return "LOST_EYE";
    }
    return "?";
}

// ---------------------------------------------------------------------------
//  PasswordSequence：一组分区编号，表示一个密码序列
//    * 作为"值的类型"对外可见，但 EyePassword 内部的两份序列（参考密码、
//      用户输入）绝不通过任何接口整体交出去 —— 只能逐位 append / 取掩码。
// ---------------------------------------------------------------------------
struct PasswordSequence
{
    std::vector<GazeZone> zones;

    bool   empty() const { return zones.empty(); }
    std::size_t size() const { return zones.size(); }
    void   clear() { zones.clear(); }
    void   push(GazeZone z) { if (isZone(z)) zones.push_back(z); }

    bool operator==(const PasswordSequence& other) const { return zones == other.zones; }
    bool operator!=(const PasswordSequence& other) const { return !(*this == other); }

    // 掩码显示：已输入位显示 '*'，未输入位显示 '_'
    // 只泄露"长度"，不泄露"内容"
    std::string mask(std::size_t total) const
    {
        std::string s(total, '_');
        for (std::size_t i = 0; i < zones.size() && i < total; ++i) s[i] = '*';
        return s;
    }
};
