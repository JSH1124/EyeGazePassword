#include "GazeMapper.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>

namespace {
double median(std::vector<double> values)
{
    if (values.empty()) return 0.0;
    std::sort(values.begin(), values.end());
    const auto middle = values.size() / 2;
    return (values[(values.size() - 1) / 2] + values[middle]) * 0.5;
}

std::array<double, 6> features(double x, double y)
{
    return { 1.0, x, y, x * x, x * y, y * y };
}

bool solve6(double matrix[6][7], std::array<double, 6>& out)
{
    for (int col = 0; col < 6; ++col) {
        int pivot = col;
        for (int row = col + 1; row < 6; ++row)
            if (std::abs(matrix[row][col]) > std::abs(matrix[pivot][col])) pivot = row;
        if (std::abs(matrix[pivot][col]) < 1e-10) return false;
        if (pivot != col)
            for (int k = col; k <= 6; ++k) std::swap(matrix[pivot][k], matrix[col][k]);
        const double scale = matrix[col][col];
        for (int k = col; k <= 6; ++k) matrix[col][k] /= scale;
        for (int row = 0; row < 6; ++row) {
            if (row == col) continue;
            const double factor = matrix[row][col];
            for (int k = col; k <= 6; ++k) matrix[row][k] -= factor * matrix[col][k];
        }
    }
    for (int i = 0; i < 6; ++i) out[i] = matrix[i][6];
    return true;
}
}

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
    spatialCalibrated_ = false;
    regressionCalibrated_ = false;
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
    spatialCalibrated_ = false;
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

    if (spatialCalibrated_ && regressionCalibrated_) {
        const double inputDx = (x - centers_[4].x) / scaleX_;
        const double inputDy = (y - centers_[4].y) / scaleY_;
        if (inputDx * inputDx + inputDy * inputDy > 2.25)
            return GazeZone::NONE;
        const auto f = features(x, y);
        double predictedX = 0.0, predictedY = 0.0;
        for (int i = 0; i < 6; ++i) {
            predictedX += regressionX_[i] * f[i];
            predictedY += regressionY_[i] * f[i];
        }
        const double px = std::max(-1.0, std::min(1.0, predictedX));
        const double py = std::max(-1.0, std::min(1.0, predictedY));
        const int c = px < -deadZone_ ? 0 : (px > deadZone_ ? 2 : 1);
        const int r = py < -deadZone_ ? 0 : (py > deadZone_ ? 2 : 1);
        if (std::isfinite(px) && std::isfinite(py)) {
            const GazeZone regressionZone = static_cast<GazeZone>(r * 3 + c);
            if (!irisCoordinates_) return regressionZone;
            if (!isZone(lastSpatialZone_)) lastSpatialZone_ = regressionZone;
            else if (regressionZone == lastSpatialZone_) pendingSpatialFrames_ = 0;
            else if (regressionZone == pendingSpatialZone_) ++pendingSpatialFrames_;
            else { pendingSpatialZone_ = regressionZone; pendingSpatialFrames_ = 1; }
            if (pendingSpatialFrames_ >= 5) {
                lastSpatialZone_ = regressionZone;
                pendingSpatialZone_ = GazeZone::NONE;
                pendingSpatialFrames_ = 0;
            }
            return lastSpatialZone_;
        }
    }

    if (spatialCalibrated_) {
        double nearest = std::numeric_limits<double>::infinity();
        double second = nearest;
        int winner = 0;
        for (int i = 0; i < 9; ++i) {
            const double dx = (x - centers_[i].x) / scaleX_;
            const double dy = (y - centers_[i].y) / scaleY_;
            const double d = dx * dx + dy * dy;
            if (d < nearest) {
                second = nearest;
                nearest = d;
                winner = i;
            } else {
                second = std::min(second, d);
            }
        }
        // 丢弃两个目标之间难区分的样本，以及远离全部标定点的样本。
        const bool confident = nearest <= 0.81 && second - nearest >= 0.12;
        if (!confident) {
            if (isZone(lastSpatialZone_) && nearest <= 1.50 && uncertainSpatialFrames_ < 6) {
                ++uncertainSpatialFrames_;
                return lastSpatialZone_;
            }
            lastSpatialZone_ = GazeZone::NONE;
            pendingSpatialZone_ = GazeZone::NONE;
            pendingSpatialFrames_ = 0;
            ++uncertainSpatialFrames_;
            return GazeZone::NONE;
        }
        uncertainSpatialFrames_ = 0;
        const GazeZone candidate = static_cast<GazeZone>(winner);
        if (!irisCoordinates_) {
            lastSpatialZone_ = candidate;
            lastSpatialDistance_ = nearest;
            return candidate;
        }
        if (!isZone(lastSpatialZone_)) {
            lastSpatialZone_ = candidate;
            lastSpatialDistance_ = nearest;
            pendingSpatialZone_ = GazeZone::NONE;
            pendingSpatialFrames_ = 0;
            return candidate;
        }
        if (candidate == lastSpatialZone_) {
            lastSpatialDistance_ = nearest;
            pendingSpatialZone_ = GazeZone::NONE;
            pendingSpatialFrames_ = 0;
            return lastSpatialZone_;
        }
        const double currentDx = (x - centers_[zoneIndex(lastSpatialZone_)].x) / scaleX_;
        const double currentDy = (y - centers_[zoneIndex(lastSpatialZone_)].y) / scaleY_;
        const double currentDistance = currentDx * currentDx + currentDy * currentDy;
        if (nearest >= currentDistance * 0.86) {
            pendingSpatialZone_ = GazeZone::NONE;
            pendingSpatialFrames_ = 0;
            return lastSpatialZone_;
        }
        if (candidate != pendingSpatialZone_) {
            pendingSpatialZone_ = candidate;
            pendingSpatialFrames_ = 1;
            return lastSpatialZone_;
        }
        ++pendingSpatialFrames_;
        if (pendingSpatialFrames_ >= 5) {
            lastSpatialZone_ = candidate;
            lastSpatialDistance_ = nearest;
            pendingSpatialZone_ = GazeZone::NONE;
            pendingSpatialFrames_ = 0;
        }
        return lastSpatialZone_;    }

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
    a.x.push_back(p.x);
    a.y.push_back(p.y);
    ++calibSamples_;

    if (calibSamples_ >= samplesPerAnchor_) {
        ++calibTargetIdx_;       // 这一点采够了，换下一个
        calibSamples_ = 0;
        return true;
    }
    return false;
}

void GazeMapper::retryCurrentTarget()
{
    if (!calibrating_ || calibTargetIdx_ >= 9) return;
    anchors_[static_cast<std::size_t>(calibTargetIdx_)] = Anchor{};
    calibSamples_ = 0;
}

bool GazeMapper::applyCalibration()
{
    // 注意：所有失败分支都必须把 calibrating_ 置 false，
    // 否则上层会每帧重试、疯狂刷日志（真机上发生过）。
    calibrating_ = false;
    calibFailed_ = true;

    if (anchors_.size() != 9 || calibTargetIdx_ != 9) return false;
    std::array<GazePoint, 9> centers{};
    std::vector<double> noiseX, noiseY;
    for (std::size_t i = 0; i < centers.size(); ++i) {
        const auto& a = anchors_[i];
        centers[i].x = median(a.x);
        centers[i].y = median(a.y);
        std::vector<double> dx, dy;
        for (std::size_t k = 0; k < a.x.size(); ++k) {
            dx.push_back(std::abs(a.x[k] - centers[i].x));
            dy.push_back(std::abs(a.y[k] - centers[i].y));
        }
        noiseX.push_back(median(dx));
        noiseY.push_back(median(dy));
    }
    std::vector<double> stepsX, stepsY;
    for (int i = 0; i < 9; ++i) {
        if (i % 3 != 2) stepsX.push_back(centers[i + 1].x - centers[i].x);
        if (i < 6) stepsY.push_back(centers[i + 3].y - centers[i].y);
    }
    if (median(stepsX) < 3.5 * median(noiseX) ||
        median(stepsY) < 3.5 * median(noiseY)) return false;
    if (!configureSpatial(centers)) return false;
    calibFailed_ = false;
    return true;
}

bool GazeMapper::configureSpatial(const std::array<GazePoint, 9>& centers)
{
    // 各列的平均 x、各行的平均 y
    double colX[3] = { 0, 0, 0 };
    double rowY[3] = { 0, 0, 0 };
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            const auto& a = centers[static_cast<std::size_t>(r * 3 + c)];
            colX[c] += a.x;
            rowY[r] += a.y;
        }
    }
    for (int i = 0; i < 3; ++i) { colX[i] /= 3.0; rowY[i] /= 3.0; }

    // 单调性检查：注视点必须随格子从左到右（上到下）单调变化，
    // 否则说明标定过程中用户没看对/头动了，结果不可信，拒绝应用
    if (!(colX[0] < colX[1] && colX[1] < colX[2])) return false;
    if (!(rowY[0] < rowY[1] && rowY[1] < rowY[2])) return false;
    const double scaleX = (colX[2] - colX[0]) * 0.5;
    const double scaleY = (rowY[2] - rowY[0]) * 0.5;
    const double minimumX = irisCoordinates_ ? 0.0035 : 0.006;
    const double minimumY = irisCoordinates_ ? 0.0030 : 0.004;
    if (scaleX < minimumX || scaleY < minimumY) return false;
    const double xGap0 = colX[1] - colX[0];
    const double xGap1 = colX[2] - colX[1];
    const double yGap0 = rowY[1] - rowY[0];
    const double yGap1 = rowY[2] - rowY[1];
    if (irisCoordinates_ &&
        (xGap0 < 0.008 || xGap1 < 0.008 || yGap0 < 0.008 || yGap1 < 0.008))
        return false;
    for (std::size_t i = 0; i < centers.size(); ++i) {
        for (std::size_t j = i + 1; j < centers.size(); ++j) {
            const double dx = (centers[i].x - centers[j].x) / scaleX;
            const double dy = (centers[i].y - centers[j].y) / scaleY;
            if (dx * dx + dy * dy < 0.30) return false;
        }
    }

    std::vector<double> xs = { (colX[0] + colX[1]) * 0.5, (colX[1] + colX[2]) * 0.5 };
    std::vector<double> ys = { (rowY[0] + rowY[1]) * 0.5, (rowY[1] + rowY[2]) * 0.5 };
    setSplits(xs, ys);

    setCalibratedIdleZone(colX[1], rowY[1]);
    if (idleZone_ > 0.0) {
        idleCenterX_ = centers[4].x;
        idleCenterY_ = centers[4].y;
        idleHalfX_ = scaleX * 0.17;
        idleHalfY_ = scaleY * 0.17;
    }
    centers_ = centers;
    scaleX_ = scaleX;
    scaleY_ = scaleY;
    spatialCalibrated_ = true;
    regressionCalibrated_ = fitRegression(centers);
    calibrated_  = true;
    legacyCalibration_ = false;
    return true;
}

bool GazeMapper::fitRegression(const std::array<GazePoint, 9>& centers)
{
    double normalX[6][7]{};
    double normalY[6][7]{};
    for (int index = 0; index < static_cast<int>(centers.size()); ++index) {
        const auto& center = centers[static_cast<std::size_t>(index)];
        const auto f = features(center.x, center.y);
        const double targetX = static_cast<double>(index % 3 - 1);
        const double targetY = static_cast<double>(index / 3 - 1);
        for (int i = 0; i < 6; ++i) {
            for (int j = 0; j < 6; ++j) {
                normalX[i][j] += f[i] * f[j];
                normalY[i][j] += f[i] * f[j];
            }
            normalX[i][6] += f[i] * targetX;
            normalY[i][6] += f[i] * targetY;
        }
    }
    // Ridge regularization keeps the quadratic map stable when nine points are nearly collinear.
    for (int i = 1; i < 6; ++i) {
        normalX[i][i] += 0.001;
        normalY[i][i] += 0.001;
    }
    return solve6(normalX, regressionX_) && solve6(normalY, regressionY_);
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
            std::snprintf(buf, sizeof(buf), "(%+.3f,%+.3f)n=%zu  ", median(a.x), median(a.y), a.x.size());
            ss << buf;
        }
        ss << "\n               ";
    }
    return ss.str();
}

bool GazeMapper::saveCalibration(const std::string& path, bool iris) const
{
    if (!calibrated_ || xSplit_.size() != 2 || ySplit_.size() != 2) return false;
    std::ofstream out(path.c_str());
    if (!out.is_open()) return false;
    out.imbue(std::locale::classic());
    out << std::setprecision(std::numeric_limits<double>::max_digits10);
    if (spatialCalibrated_) {
        out << (iris ? "# EyeGazePassword calibration v4 iris\n" : "# EyeGazePassword calibration v3\n");
        for (const auto& center : centers_) out << center.x << ' ' << center.y << '\n';
        out.close();
        return !out.fail();
    }
    out << "# EyeGazePassword calibration " << (legacyCalibration_ ? "v1" : "v2") << '\n';
    out << "splits " << xSplit_[0] << ' ' << xSplit_[1] << ' '
                      << ySplit_[0] << ' ' << ySplit_[1] << '\n';
    out << "idle " << idleCenterX_ << ' ' << idleCenterY_ << '\n';
    out.close();
    return !out.fail();
}

bool GazeMapper::loadCalibration(const std::string& path, bool iris)
{
    std::ifstream in(path.c_str());
    if (!in.is_open()) return false;
    in.imbue(std::locale::classic());

    std::string header;
    std::getline(in, header);
    if (!header.empty() && header.back() == '\r') header.pop_back();
    const bool irisProfile = header == "# EyeGazePassword calibration v4 iris";
    if (iris != irisProfile) return false;
    if (irisProfile || header == "# EyeGazePassword calibration v3") {
        std::array<GazePoint, 9> centers{};
        for (auto& center : centers) {
            if (!(in >> center.x >> center.y) || !std::isfinite(center.x) || !std::isfinite(center.y) ||
                std::abs(center.x) > 1.0 || std::abs(center.y) > 1.0) return false;
        }
        std::string extra;
        if ((in >> extra) || in.bad() || !configureSpatial(centers)) return false;
        calibrating_ = false;
        calibFailed_ = false;
        return true;
    }
    in.clear();
    in.seekg(0);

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
