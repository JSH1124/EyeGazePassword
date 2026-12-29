#include "GazeMapper.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>

GazeMapper::GazeMapper(int rows, int cols)
{
    setGrid(rows, cols);
}

void GazeMapper::setGrid(int rows, int cols)
{
    rows_ = (rows > 0) ? rows : 3;
    cols_ = (cols > 0) ? cols : 3;
    rebuildSplits();
}

void GazeMapper::setDeadZone(double dead)
{
    deadZone_ = std::max(0.0, std::min(1.0, dead));
    rebuildSplits();
}

void GazeMapper::setIdleZone(double idle)
{
    idleZone_  = std::max(0.0, std::min(1.0, idle));
    idleHalfX_ = idleZone_;
    idleHalfY_ = idleZone_;
}

void GazeMapper::rebuildSplits()
{
    auto build = [this](int n, std::vector<double>& out) {
        out.clear();
        if (n < 2) return;
        if (n == 3) {
            // 九宫格：左右/上下两条分界线 = ±死区
            out.push_back(-deadZone_);
            out.push_back(deadZone_);
        } else {
            // 其它格数：在 [-1,1] 上均匀切
            for (int i = 1; i < n; ++i)
                out.push_back(-1.0 + 2.0 * i / n);
        }
    };
    build(cols_, xSplit_);
    build(rows_, ySplit_);
}

void GazeMapper::setSplits(const std::vector<double>& xSplit, const std::vector<double>& ySplit)
{
    if (!xSplit.empty()) {
        xSplit_ = xSplit;
        std::sort(xSplit_.begin(), xSplit_.end());
        cols_ = static_cast<int>(xSplit_.size()) + 1;
    }
    if (!ySplit.empty()) {
        ySplit_ = ySplit;
        std::sort(ySplit_.begin(), ySplit_.end());
        rows_ = static_cast<int>(ySplit_.size()) + 1;
    }
}

void GazeMapper::resetSplits()
{
    rebuildSplits();
    idleCenterX_ = 0.0;
    idleCenterY_ = 0.0;
    idleHalfX_   = idleZone_;
    idleHalfY_   = idleZone_;
    calibrated_  = false;
    legacyCalibration_ = false;
}

GazeZone GazeMapper::mapToZone(const GazePoint& pt) const
{
    if (!pt.valid || !std::isfinite(pt.x) || !std::isfinite(pt.y)) return GazeZone::NONE;

    // 夹到 [-1,1]，防止极端抖动越界
    const double x = std::max(-1.0, std::min(1.0, pt.x));
    const double y = std::max(-1.0, std::min(1.0, pt.y));

    // 正中央待机区：发呆时不该选中任何格，直接返回 NONE
    // （标定后待机区中心与半径都会跟着实测结果缩放，见 applyCalibration）
    if (std::fabs(x - idleCenterX_) < idleHalfX_ &&
        std::fabs(y - idleCenterY_) < idleHalfY_)
        return GazeZone::NONE;

    int c = 0;
    for (double s : xSplit_) if (x > s) ++c;
    int r = 0;
    for (double s : ySplit_) if (y > s) ++r;

    if (c < 0) c = 0;
    if (c >= cols_) c = cols_ - 1;
    if (r < 0) r = 0;
    if (r >= rows_) r = rows_ - 1;

    const int idx = r * cols_ + c;
    if (idx < 0 || idx > 8) return GazeZone::NONE;   // 目前只支持 3x3 的密码语义
    return static_cast<GazeZone>(idx);
}

// ===========================================================================
//  E1 九点标定
// ===========================================================================

void GazeMapper::beginCalibration()
{
    anchors_.assign(9, Anchor{});
    calibrating_    = true;
    calibFailed_    = false;
    calibTargetIdx_ = 0;
    calibSamples_   = 0;
}

void GazeMapper::cancelCalibration()
{
    calibrating_    = false;
    calibTargetIdx_ = 0;
    calibSamples_   = 0;
    anchors_.clear();
}

void GazeMapper::setSamplesPerAnchor(int n)
{
    samplesPerAnchor_ = (n > 0) ? n : 1;
}

GazeZone GazeMapper::calibrationTarget() const
{
    if (!calibrating_ || calibTargetIdx_ >= 9) return GazeZone::NONE;
    return static_cast<GazeZone>(calibTargetIdx_);
}

int GazeMapper::calibrationDone() const
{
    return std::min(calibTargetIdx_, 9);
}

bool GazeMapper::feedCalibrationSample(const GazePoint& p)
{
    if (!calibrating_ || calibTargetIdx_ >= 9) return false;
    if (!p.valid || p.degraded || !std::isfinite(p.x) || !std::isfinite(p.y) ||
        std::fabs(p.x) > 1.0 || std::fabs(p.y) > 1.0) return false;

    Anchor& a = anchors_[static_cast<std::size_t>(calibTargetIdx_)];
    a.sumX += p.x;
    a.sumY += p.y;
    ++a.count;
    ++calibSamples_;

    if (calibSamples_ >= samplesPerAnchor_) {
        ++calibTargetIdx_;       // 这一点采够了，换下一个
        calibSamples_ = 0;
        return true;
    }
    return false;
}

bool GazeMapper::applyCalibration()
{
    // 注意：所有失败分支都必须把 calibrating_ 置 false，
    // 否则上层会每帧重试、疯狂刷日志（真机上发生过）。
    calibrating_ = false;
    calibFailed_ = true;

    if (anchors_.size() != 9) return false;
    for (const auto& a : anchors_)
        if (a.count <= 0) return false;          // 有点没采到，拒绝应用

    // 各列的平均 x、各行的平均 y
    double colX[3] = { 0, 0, 0 };
    double rowY[3] = { 0, 0, 0 };
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            const Anchor& a = anchors_[static_cast<std::size_t>(r * 3 + c)];
            colX[c] += a.meanX();
            rowY[r] += a.meanY();
        }
    }
    for (int i = 0; i < 3; ++i) { colX[i] /= 3.0; rowY[i] /= 3.0; }

    // 单调性检查：注视点必须随格子从左到右（上到下）单调变化，
    // 否则说明标定过程中用户没看对/头动了，结果不可信，拒绝应用
    if (!(colX[0] < colX[1] && colX[1] < colX[2])) return false;
    if (!(rowY[0] < rowY[1] && rowY[1] < rowY[2])) return false;

    std::vector<double> xs = { (colX[0] + colX[1]) * 0.5, (colX[1] + colX[2]) * 0.5 };
    std::vector<double> ys = { (rowY[0] + rowY[1]) * 0.5, (rowY[1] + rowY[2]) * 0.5 };
    setSplits(xs, ys);

    setCalibratedIdleZone(colX[1], rowY[1]);
    calibFailed_ = false;
    calibrated_  = true;
    legacyCalibration_ = false;
    return true;
}

void GazeMapper::setCalibratedIdleZone(double x, double y)
{
    idleCenterX_ = x;
    idleCenterY_ = y;
    // 用到最近分界的距离，待机区始终留在中心格内，兼容不对称量程。
    const double fraction = idleZone_ > 0.0 ? 0.35 : 0.0;
    idleHalfX_ = std::min(x - xSplit_[0], xSplit_[1] - x) * fraction;
    idleHalfY_ = std::min(y - ySplit_[0], ySplit_[1] - y) * fraction;
}

std::string GazeMapper::calibrationSummary() const
{
    if (!calibrated_ || xSplit_.size() != 2 || ySplit_.size() != 2) return "(not calibrated)";
    char buf[256];
    std::snprintf(buf, sizeof(buf),
        "xSplit=[%+.4f, %+.4f] ySplit=[%+.4f, %+.4f] idle=(%+.4f,%+.4f) half=(%.4f,%.4f)",
        xSplit_[0], xSplit_[1], ySplit_[0], ySplit_[1],
        idleCenterX_, idleCenterY_, idleHalfX_, idleHalfY_);
    return buf;
}

std::string GazeMapper::calibrationReport() const
{
    if (anchors_.size() != 9) return "(no samples)";
    std::ostringstream ss;
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            const Anchor& a = anchors_[static_cast<std::size_t>(r * 3 + c)];
            char buf[64];
            std::snprintf(buf, sizeof(buf), "(%+.3f,%+.3f)n=%d  ", a.meanX(), a.meanY(), a.count);
            ss << buf;
        }
        ss << "\n               ";
    }
    return ss.str();
}

bool GazeMapper::saveCalibration(const std::string& path) const
{
    if (!calibrated_ || xSplit_.size() != 2 || ySplit_.size() != 2) return false;
    std::ofstream out(path.c_str());
    if (!out.is_open()) return false;
    out.imbue(std::locale::classic());
    out << std::setprecision(std::numeric_limits<double>::max_digits10);
    out << "# EyeGazePassword calibration " << (legacyCalibration_ ? "v1" : "v2") << '\n';
    out << "splits " << xSplit_[0] << ' ' << xSplit_[1] << ' '
                      << ySplit_[0] << ' ' << ySplit_[1] << '\n';
    out << "idle " << idleCenterX_ << ' ' << idleCenterY_ << '\n';
    out.close();
    return !out.fail();
}

bool GazeMapper::loadCalibration(const std::string& path)
{
    std::ifstream in(path.c_str());
    if (!in.is_open()) return false;

    std::string line;
    bool gotSplits = false;
    bool gotIdle = false;
    bool legacy = true;
    double left = 0.0, right = 0.0, top = 0.0, bottom = 0.0;
    double centerX = 0.0, centerY = 0.0;
    while (std::getline(in, line)) {
        std::istringstream ss(line);
        ss.imbue(std::locale::classic());
        std::string tag;
        if (line == "# EyeGazePassword calibration v2" ||
            line == "# EyeGazePassword calibration v2\r") legacy = false;
        if (!(ss >> tag) || tag[0] == '#') continue;
        std::string extra;
        if (tag == "splits") {
            if (gotSplits || !(ss >> left >> right >> top >> bottom) || (ss >> extra))
                return false;
            gotSplits = true;
        } else if (tag == "idle") {
            if (gotIdle || !(ss >> centerX >> centerY) || (ss >> extra)) return false;
            gotIdle = true;
        } else {
            return false;
        }
    }
    if (in.bad() || !gotSplits || !(-1.0 <= left && left < right && right <= 1.0) ||
        !(-1.0 <= top && top < bottom && bottom <= 1.0)) return false;
    if (!gotIdle) {
        centerX = (left + right) * 0.5;
        centerY = (top + bottom) * 0.5;
    }
    if (!(left < centerX && centerX < right && top < centerY && centerY < bottom))
        return false;

    setSplits({ left, right }, { top, bottom });
    setCalibratedIdleZone(centerX, centerY);
    calibrated_ = true;
    legacyCalibration_ = legacy;
    calibrating_ = false;
    calibFailed_ = false;
    return true;
}
