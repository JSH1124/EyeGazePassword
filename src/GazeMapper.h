// ============================================================================
//  GazeMapper.h —— 注视点 → 九宫格分区（数据抽象 + 行为抽象）
// ----------------------------------------------------------------------------
//  数据抽象：分区边界表 xSplit/ySplit、死区、待机区、标定锚点全部 private；
//            外部拿不到，也无法直接改边界 —— 只能通过 setGrid / setDeadZone
//            这类高层行为去调整。
//  行为抽象：外部只问"这个注视点落在哪一格"（mapToZone），
//            不关心 3 段分界的比较逻辑、也不关心以后换成 4 宫格/12 宫格。
//
//  ---- 扩展项 E1：九点引导式标定 ----
//  为什么标定逻辑放在 GazeMapper 而不是新开一个类？
//    因为"分区边界"是 GazeMapper 的私有数据，只有它有权改。
//    把标定放进映射器，符合"谁拥有数据，谁提供操作它的行为"这一封装原则；
//    也不破坏老师 docx 定的 6 类结构。
//
//  标定原理（比原 demo 的"自动量程"可靠得多）：
//    逐格采集有效注视点，以两轴中值代表各格。按实际量程缩放距离，
//    选择最近的二维锚点，并拒绝边界附近与标定范围之外的观测。
// ============================================================================
#pragma once

#include <string>
#include <array>
#include <vector>
#include "GazeTypes.h"

class GazeMapper
{
public:
    explicit GazeMapper(int rows = 3, int cols = 3);

    // ---- 行为抽象：外部唯一需要知道的映射动作 ----
    GazeZone mapToZone(const GazePoint& pt) const;

    // ---- 高层配置行为（不是算法细节）----
    void setGrid(int rows, int cols);
    // dead: 三段分界线，|x|>dead 才进左右列
    // idle: 正中央待机区半径，落在里面返回 ZONE_NONE（发呆不选格）
    void setDeadZone(double dead);
    void setIdleZone(double idle);

    // 直接指定分界值（标定结果也走这里落地）
    void setSplits(const std::vector<double>& xSplit, const std::vector<double>& ySplit);
    void resetSplits();

    int rows() const { return rows_; }
    int cols() const { return cols_; }

    // ---- E1 九点标定（行为抽象：外部只管"开始 / 喂样本 / 结束"）----
    void        beginCalibration();
    void        cancelCalibration();
    bool        isCalibrating() const { return calibrating_; }
    bool        isCalibrated()  const { return calibrated_; }
    bool        usesLegacyCalibration() const { return legacyCalibration_; }
    bool        hasSpatialCalibration() const { return spatialCalibrated_; }
    GazeZone    calibrationTarget() const;   // 当前该注视哪一格
    int         calibrationDone() const;     // 已采完几个点 (0..9)
    int         calibrationTotal() const { return 9; }
    double      calibrationProgress() const { return static_cast<double>(calibSamples_) / samplesPerAnchor_; }
    void        setSamplesPerAnchor(int n);

    // 喂一个注视样本；返回 true 表示"当前这一点刚采完，可以换下一个"
    bool        feedCalibrationSample(const GazePoint& p);
    void        retryCurrentTarget();
    // 用采到的 9 个锚点算分界线；成功返回 true
    // 无论成功失败，调用后都会退出标定状态（失败时 calibrating_=false），
    // 避免上层每帧反复重试（真机上刷了几百行 FAILED 的教训）。
    bool        applyCalibration();
    bool        calibrationFailed() const { return calibFailed_; }
    // 标定诊断：把 9 个锚点的均值打出来，失败时用来判断是不是没看对
    std::string calibrationReport() const;
    // 标定结果摘要：分界线、待机区中心与半径（成功后打印，便于判断量程是否合理）
    std::string calibrationSummary() const;

    // 标定结果持久化（E1 里"可存文件复用"）
    bool        saveCalibration(const std::string& path, bool iris = false) const;
    bool        loadCalibration(const std::string& path, bool iris = false);
    void        setIrisCoordinates(bool enabled) { irisCoordinates_ = enabled; }

private:
    // ---- 以下全是内部数据，外部不可见 ----
    struct Anchor
    {
        std::vector<double> x;
        std::vector<double> y;
    };

    bool configureSpatial(const std::array<GazePoint, 9>& centers);
    bool fitRegression(const std::array<GazePoint, 9>& centers);
    void rebuildSplits();
    void setCalibratedIdleZone(double x, double y);

    int rows_;
    int cols_;
    double deadZone_  = 0.35;
    double idleZone_  = 0.15;
    std::vector<double> xSplit_;   // 列分界，升序，size = cols-1
    std::vector<double> ySplit_;   // 行分界，升序，size = rows-1

    // 待机区中心：默认 (0,0)；标定后移到实测的"正中"位置
    double idleCenterX_ = 0.0;
    double idleCenterY_ = 0.0;
    // 待机区半宽/半高（分开存，因为标定后横纵比例可能不同）。
    // 注意：标定后必须按"格子尺寸"重新算，不能用固定 0.15 ——
    // 真机上这个 bug 导致待机半径比整个眼动量程还大，一个格子都选不中。
    double idleHalfX_ = 0.15;
    double idleHalfY_ = 0.15;

    // 标定状态
    bool   calibrating_     = false;
    bool   calibrated_      = false;
    bool   calibFailed_     = false;
    bool   legacyCalibration_ = false;
    bool   spatialCalibrated_  = false;
    bool   irisCoordinates_    = false;
    std::array<GazePoint, 9> centers_{};
    mutable GazeZone lastSpatialZone_ = GazeZone::NONE;
    mutable GazeZone pendingSpatialZone_ = GazeZone::NONE;
    mutable int pendingSpatialFrames_ = 0;
    mutable int uncertainSpatialFrames_ = 0;
    mutable double lastSpatialDistance_ = 0.0;
    std::array<double, 6> regressionX_{};
    std::array<double, 6> regressionY_{};
    bool regressionCalibrated_ = false;
    double scaleX_ = 1.0;
    double scaleY_ = 1.0;
    int    calibTargetIdx_  = 0;    // 正在采第几个点（0..8）
    int    calibSamples_    = 0;    // 当前点已采样本数
    int    samplesPerAnchor_ = 15;
    std::vector<Anchor> anchors_;   // 9 个锚点
};
