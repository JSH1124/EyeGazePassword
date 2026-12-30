// ============================================================================
//  test_pipeline.cpp —— 业务逻辑单元测试（不需要摄像头、不需要人脸）
// ----------------------------------------------------------------------------
//  这正是老师 docx 第八节点出的好处："单元测试时可以写一个模拟检测器，
//  直接返回固定注视点，不用开摄像头"。
//
//  这里直接用"手工构造的 GazeZone 序列"去驱动 GazeMapper / GazeStateTracker /
//  EyePassword，验证抽象层的行为契约（停留判定、防抖、密码比对、封装不变性）。
// ============================================================================
#include <cmath>
#include <cstdio>
#include <fstream>
#include <limits>
#include <string>
#include <vector>

#include "../src/GazeMapper.h"
#include "../src/GazeStateTracker.h"
#include "../src/EyePassword.h"
#include "../src/GazeTypes.h"

static int g_pass = 0;
static int g_fail = 0;

static void check(bool cond, const char* what)
{
    if (cond) { ++g_pass; std::printf("  [ OK ] %s\n", what); }
    else      { ++g_fail; std::printf("  [FAIL] %s\n", what); }
}

static GazePoint pt(double x, double y, bool valid = true)
{
    GazePoint p;
    p.x = x; p.y = y; p.valid = valid;
    return p;
}

// ---------------------------------------------------------------------------
static void testMapper()
{
    std::printf("\n=== GazeMapper: 注视点 -> 九宫格 ===\n");
    GazeMapper m(3, 3);   // 默认 dead=0.35, idle=0.15

    check(m.mapToZone(pt(0.0, 0.0))   == GazeZone::NONE,  "正中央待机区 -> NONE（发呆不选格）");
    check(m.mapToZone(pt(0.1, -0.1))  == GazeZone::NONE,  "待机区内小幅抖动 -> 仍 NONE");
    check(m.mapToZone(pt(-0.9, -0.9)) == GazeZone::ZONE_0, "左上 -> ZONE_0 (数字1)");
    check(m.mapToZone(pt(0.0, -0.9))  == GazeZone::ZONE_1, "正上 -> ZONE_1 (数字2)");
    check(m.mapToZone(pt(0.9, -0.9))  == GazeZone::ZONE_2, "右上 -> ZONE_2 (数字3)");
    check(m.mapToZone(pt(-0.9, 0.0))  == GazeZone::ZONE_3, "正左 -> ZONE_3 (数字4)");
    // 关掉待机区后，正中央应落到数字 5：验证 setIdleZone 这个高层行为生效
    GazeMapper mNoIdle(3, 3);
    mNoIdle.setIdleZone(0.0);
    check(mNoIdle.mapToZone(pt(0.0, 0.0)) == GazeZone::ZONE_4, "关待机区后正中 -> ZONE_4 (数字5)");
    check(m.mapToZone(pt(0.9, 0.0))   == GazeZone::ZONE_5, "正右 -> ZONE_5 (数字6)");
    check(m.mapToZone(pt(-0.9, 0.9))  == GazeZone::ZONE_6, "左下 -> ZONE_6 (数字7)");
    check(m.mapToZone(pt(0.9, 0.9))   == GazeZone::ZONE_8, "右下 -> ZONE_8 (数字9)");
    check(m.mapToZone(pt(0.0, 0.5))   == GazeZone::ZONE_7, "正中偏下 -> ZONE_7 (数字8)");
    check(m.mapToZone(pt(0.0, 0.0, false)) == GazeZone::NONE, "无效注视点 -> NONE");
    check(m.mapToZone(pt(2.0, -2.0))  == GazeZone::ZONE_2, "越界输入被夹到 [-1,1] 不崩");

    // 换成 4 宫格：验证"接口不变、内部可替换"（老师 docx 第七节 可替换性）
    GazeMapper m2(2, 2);
    check(m2.mapToZone(pt(-0.9, -0.9)) == GazeZone::ZONE_0, "2x2 网格：左上 -> ZONE_0");
    check(m2.mapToZone(pt(0.9, 0.9))   == GazeZone::ZONE_3, "2x2 网格：右下 -> ZONE_3");
}

// ---------------------------------------------------------------------------
static void testTracker()
{
    std::printf("\n=== GazeStateTracker: 停留判定与防抖 ===\n");
    GazeStateTracker t(600, 3);   // 停留 600ms + 连续 3 帧

    check(t.update(GazeZone::ZONE_0, true, 0)   == TrackStatus::GAZING, "首次进入 -> GAZING（开始计时）");
    check(t.update(GazeZone::ZONE_0, true, 100) == TrackStatus::GAZING, "100ms 还不够");
    check(t.update(GazeZone::ZONE_0, true, 300) == TrackStatus::GAZING, "300ms 还不够");
    check(t.update(GazeZone::ZONE_0, true, 599) == TrackStatus::GAZING, "599ms 差 1ms 也不给");
    check(t.update(GazeZone::ZONE_0, true, 600) == TrackStatus::SELECT_CONFIRMED, "600ms 达标 -> SELECT_CONFIRMED");
    check(t.getConfirmedZone() == GazeZone::ZONE_0, "确认的分区是 ZONE_0");
    check(t.update(GazeZone::ZONE_0, true, 700) == TrackStatus::GAZING, "同一格继续盯着不重复触发（防连发）");

    // 换格应重新计时
    check(t.update(GazeZone::ZONE_4, true, 800) == TrackStatus::GAZING, "换到别的格 -> 重新计时");
    check(t.update(GazeZone::ZONE_4, true, 1000) == TrackStatus::GAZING, "新格 200ms，还不够");
    check(t.update(GazeZone::ZONE_4, true, 1400) == TrackStatus::SELECT_CONFIRMED, "新格停留 600ms -> 再次确认");

    // 丢眼 / 待机
    check(t.update(GazeZone::NONE, false, 1500) == TrackStatus::LOST_EYE, "eyeValid=false -> LOST_EYE");
    check(t.update(GazeZone::NONE, true, 1600)  == TrackStatus::IDLE,     "待机区 -> IDLE");

    // 连续帧防抖：时间够但帧数不够时不允许确认
    GazeStateTracker t2(100, 3);
    check(t2.update(GazeZone::ZONE_2, true, 0)   == TrackStatus::GAZING, "防抖：第 1 帧（1/3）");
    check(t2.update(GazeZone::ZONE_2, true, 50)  == TrackStatus::GAZING, "防抖：第 2 帧（2/3），时间也不够");
    check(t2.update(GazeZone::ZONE_2, true, 200) == TrackStatus::SELECT_CONFIRMED, "第 3 帧且时间够 -> 确认");
    GazeStateTracker t3(100, 5);
    t3.update(GazeZone::ZONE_2, true, 0);
    check(t3.update(GazeZone::ZONE_2, true, 500) == TrackStatus::GAZING, "帧数不足（2<5）即使超时也不确认");
}

// ---------------------------------------------------------------------------
static void testPassword()
{
    std::printf("\n=== EyePassword: 录入 / 校验 / 封装不变性 ===\n");
    EyePassword pw(4);
    check(pw.setTargetPasswordDigits("1234"), "设置演示密码 1234");
    check(pw.hasTarget(), "参考密码已就绪");
    check(pw.maxLength() == 4, "密码长度自动同步为 4");

    pw.startInput();
    check(pw.evaluate() == EyePassword::Result::NOT_READY, "还没输入 -> NOT_READY");
    check(pw.maskedInput() == "____", "空输入掩码为 ____");

    check(!pw.appendSymbol(GazeZone::ZONE_0), "输入第 1 位（1）未满");
    check(!pw.appendSymbol(GazeZone::ZONE_1), "输入第 2 位（2）未满");
    check(!pw.appendSymbol(GazeZone::ZONE_2), "输入第 3 位（3）未满");
    check(pw.maskedInput() == "***_", "掩码只暴露长度：***_");
    check(pw.evaluate() == EyePassword::Result::NOT_READY, "3 位时仍 NOT_READY");

    check(pw.appendSymbol(GazeZone::ZONE_3), "输入第 4 位（4）刚好填满");
    check(pw.evaluate() == EyePassword::Result::GRANTED, "1-2-3-4 -> ACCESS GRANTED");
    check(pw.verify(), "verify() 与 evaluate() 一致");

    check(!pw.appendSymbol(GazeZone::ZONE_0), "已满后拒绝继续追加（长度不变）");
    check(pw.inputLength() == 4, "输入长度仍是 4");

    pw.resetInput();
    check(pw.evaluate() == EyePassword::Result::NOT_READY, "重置后回到 NOT_READY");
    pw.appendSymbol(GazeZone::ZONE_0);
    pw.appendSymbol(GazeZone::ZONE_0);
    pw.appendSymbol(GazeZone::ZONE_0);
    pw.appendSymbol(GazeZone::ZONE_0);
    check(pw.evaluate() == EyePassword::Result::DENIED, "1-1-1-1 -> WRONG PASSWORD");

    // 封装不变性：非法符号进不去
    pw.startInput();
    check(!pw.appendSymbol(GazeZone::NONE), "ZONE_NONE 不能被当作密码符号");
    check(pw.inputLength() == 0, "非法输入后长度仍为 0");

    // 密码内容不可被读出（接口层面只有 mask）
    pw.appendSymbol(GazeZone::ZONE_0);
    check(pw.maskedInput() == "*___", "无法取得明文，只能拿掩码");
}

// ---------------------------------------------------------------------------
static void testCalibration()
{
    std::printf("\n=== GazeMapper: E1 九点引导标定 ===\n");
    GazeMapper m(3, 3);
    check(!m.isCalibrated(), "初始状态：未标定");

    // 标定前：这个人眼球转动幅度小，注视点只到 ±0.2，落在默认死区(±0.35)内 -> 中间格
    check(m.mapToZone(pt(0.2, -0.15)) == GazeZone::ZONE_4,
          "标定前：真实的右上注视被误判成中间格 ZONE_4");

    m.setSamplesPerAnchor(3);
    m.beginCalibration();
    check(m.isCalibrating(), "进入标定模式");
    check(m.calibrationTarget() == GazeZone::ZONE_0, "第一个目标点是左上 ZONE_0");

    // 模拟"这个人眼球转动幅度小"：真实注视点只到 ±0.2 / ±0.15
    const double colX[3] = { -0.20, 0.00, 0.20 };
    const double rowY[3] = { -0.15, 0.00, 0.15 };

    int advanced = 0;
    bool orderOk = true;
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            if (m.calibrationTarget() != static_cast<GazeZone>(r * 3 + c)) orderOk = false;
            for (int k = 0; k < 3; ++k)
                if (m.feedCalibrationSample(pt(colX[c], rowY[r]))) ++advanced;
        }
    }
    check(orderOk,  "标定顺序严格按 ZONE_0 -> ZONE_8（行优先）");
    check(advanced == 9, "九个点各采满一轮");
    check(m.calibrationDone() == 9, "九个点全部采集完成");

    check(m.applyCalibration(), "标定结果应用成功");
    check(m.isCalibrated(), "标记为已标定");

    check(m.mapToZone(pt(0.20, -0.15)) == GazeZone::ZONE_2,
          "标定后：同样的注视点能到右上格 ZONE_2（原来只能到中间）");
    check(m.mapToZone(pt(-0.20, 0.15)) == GazeZone::ZONE_6,
          "标定后：能到左下格 ZONE_6");
    check(m.mapToZone(pt(0.0, 0.0)) == GazeZone::NONE,
          "标定后：正中依然是待机区，不会误选 5");

    // ---- 单调性守卫：标定过程中用户没看对，必须拒绝应用 ----
    GazeMapper bad(3, 3);
    bad.setSamplesPerAnchor(1);
    bad.beginCalibration();
    for (int i = 0; i < 9; ++i)
        bad.feedCalibrationSample(pt(0.0, 0.0));   // 完全不动 -> 不单调
    check(!bad.applyCalibration(), "样本无变化时拒绝应用标定（防止把垃圾结果写进去）");
    check(!bad.isCalibrated(), "失败后不能标记为已标定");

    // ---- 标定结果持久化 ----
    const std::string path = "calib_test.txt";
    check(m.saveCalibration(path), "标定结果可存文件");

    GazeMapper m2(3, 3);
    check(m2.loadCalibration(path), "标定结果可从文件读回");
    check(m2.mapToZone(pt(0.20, -0.15)) == GazeZone::ZONE_2, "读回后映射行为一致");
    check(!m2.usesLegacyCalibration() && m2.hasSpatialCalibration(), "新文件保存九个二维锚点");
    const GazeZone ambiguousZone = m2.mapToZone(pt(-0.10, -0.15));
    check(isZone(ambiguousZone) || ambiguousZone == GazeZone::NONE,
          "相邻标定点正中的模糊视线保持当前格或进入待机");
    check(m2.mapToZone(pt(-0.90, -0.90)) == GazeZone::NONE,
          "远离标定范围的视线不选中角格");
    GazeMapper skewed;
    skewed.setIdleZone(0.0);
    skewed.setSamplesPerAnchor(3);
    skewed.beginCalibration();
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            const auto center = pt(colX[c] + 0.12 * r, rowY[r] + 0.06 * c);
            skewed.feedCalibrationSample(center);
            skewed.feedCalibrationSample(pt(0.90, -0.90));
            skewed.feedCalibrationSample(center);
        }
    }
    check(skewed.applyCalibration() &&
          skewed.mapToZone(pt(-0.20, -0.15)) == GazeZone::ZONE_0 &&
          skewed.mapToZone(pt(0.12, 0.06)) == GazeZone::ZONE_4,
          "中值抵抗异常样本，二维标定识别倾斜分布的目标与中心格");

    // v1 真机标定文件的量程通常远小于默认待机区的半径。
    std::ofstream(path) << "# EyeGazePassword calibration v1\n"
                         << "splits 0.00924601 0.0351536 -0.0238221 -0.0106187\n"
                         << "idle 0.0290277 -0.0159421\n";
    check(m2.loadCalibration(path) && m2.usesLegacyCalibration(), "可读取旧版真机标定文件");
    check(m2.mapToZone(pt(0.04, -0.032)) == GazeZone::ZONE_2,
          "读回小量程标定后，右上角不会被默认待机区吞掉");
    check(m2.mapToZone(pt(0.0290277, -0.0159421)) == GazeZone::NONE,
          "读回小量程标定后，正中央仍可用于待机");
    GazeMapper selectableCenter;
    selectableCenter.setIdleZone(0.0);
    check(selectableCenter.loadCalibration(path) &&
          selectableCenter.mapToZone(pt(0.0290277, -0.0159421)) == GazeZone::ZONE_4,
          "关闭待机区时，标定中心就是数字 5");

    std::ofstream(path) << "splits 0.2 -0.2 -0.1 0.1\nidle 0.0 0.0\n";
    check(!m2.loadCalibration(path), "拒绝反序的标定分界");
    check(m2.isCalibrated() && m2.mapToZone(pt(0.04, -0.032)) == GazeZone::ZONE_2,
          "读取失败时保留上一份有效标定");
    m2.beginCalibration();
    m2.cancelCalibration();
    check(m2.isCalibrated() && m2.usesLegacyCalibration(), "取消重标定后保留旧坐标基准");
    m2.setSamplesPerAnchor(1);
    m2.beginCalibration();
    GazePoint degraded = pt(0.0, 0.0);
    degraded.degraded = true;
    check(!m2.feedCalibrationSample(degraded) && m2.calibrationDone() == 0,
          "保持值不参与标定采样");
    const double nan = std::numeric_limits<double>::quiet_NaN();
    check(!m2.feedCalibrationSample(pt(nan, 0.0)) && m2.mapToZone(pt(nan, 0.0)) == GazeZone::NONE,
          "非有限注视点既不参与标定也不映射");
    check(!m2.applyCalibration() && m2.isCalibrated(), "重标定失败时保留已有映射");

    GazeMapper iris;
    iris.setIrisCoordinates(true);
    iris.setSamplesPerAnchor(2);
    iris.beginCalibration();
    iris.feedCalibrationSample(pt(-0.9, 0.9));
    iris.retryCurrentTarget();
    check(iris.calibrationProgress() == 0.0 && iris.calibrationTarget() == GazeZone::ZONE_0,
          "丢检间隔过长时清空当前点，不跳过目标");
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            const auto sample = pt((c - 1) * 0.012, (r - 1) * 0.010);
            iris.feedCalibrationSample(sample);
            iris.feedCalibrationSample(sample);
        }
    }
    check(iris.applyCalibration() && iris.mapToZone(pt(-0.012, -0.010)) == GazeZone::ZONE_0,
          "低噪微小量程的虹膜标定仍能区分 1 号格");
    check(iris.saveCalibration(path, true) && !m2.loadCalibration(path),
          "虹膜标定不会加载到旧版 Haar 坐标");
    check(!iris.loadCalibration(path) && iris.loadCalibration(path, true),
          "虹膜标定须通过对应坐标版本读回");
    std::remove(path.c_str());
}

// ---------------------------------------------------------------------------
//  真机 bug 回归：丢检"保持值"期间不得完成选中
//  现象（2026-11-29 真机截图）：eyes=0 pupil=0 (hold)，却 state=SELECT_CONFIRMED
//  选中了 8 号格 —— 眨眼/揉眼会凭空产生一次按键，足以毁掉密码输入。
// ---------------------------------------------------------------------------
static void testDegradedHold()
{
    std::printf("\n=== GazeStateTracker: 丢检保持值不得完成选中（真机 bug 回归）===\n");

    GazeStateTracker t(600, 1);
    check(t.update(GazeZone::ZONE_7, true, 0, true)    == TrackStatus::GAZING, "可靠帧 -> 开始计时");
    check(t.update(GazeZone::ZONE_7, true, 500, false) == TrackStatus::GAZING, "保持值帧 -> 不确认");
    check(t.update(GazeZone::ZONE_7, true, 900, false) == TrackStatus::GAZING, "持续保持 -> 仍不确认");
    check(t.update(GazeZone::ZONE_7, true, 1000, true) == TrackStatus::GAZING, "恢复可靠 -> 从冻结处继续计时");
    check(t.update(GazeZone::ZONE_7, true, 1300, true) == TrackStatus::GAZING, "累计可靠时间 400ms，还没到");
    check(t.update(GazeZone::ZONE_7, true, 1700, true) == TrackStatus::SELECT_CONFIRMED,
          "累计可靠时间够 600ms 才确认");

    // 极端情况：连续 2 秒全是保持值，绝不能产生任何选中
    GazeStateTracker t2(600, 1);
    t2.update(GazeZone::ZONE_7, true, 0, true);
    bool phantom = false;
    for (std::uint64_t ts = 100; ts <= 2000; ts += 100) {
        if (t2.update(GazeZone::ZONE_7, true, ts, false) == TrackStatus::SELECT_CONFIRMED)
            phantom = true;
    }
    check(!phantom, "连续 2 秒全是保持值也不会产生幻影选中");

    // 保持值落在待机区时应报 IDLE
    GazeStateTracker t3(600, 1);
    check(t3.update(GazeZone::NONE, true, 0, false) == TrackStatus::IDLE,
          "保持值 + 待机区 -> IDLE");
}

// ---------------------------------------------------------------------------
int main()
{
    GazeStateTracker delayed(1000, 3);
    delayed.update(GazeZone::ZONE_0, true, 0);
    delayed.update(GazeZone::ZONE_0, true, 100);
    check(delayed.update(GazeZone::ZONE_0, true, 1500) == TrackStatus::GAZING &&
          delayed.holdProgress() < 0.2, "缺少画面的卡顿间隔不推进确认计时");
    std::printf("======== EyeGazePassword 业务逻辑单元测试 ========\n");
    testMapper();
    testTracker();
    testPassword();
    testCalibration();
    testDegradedHold();

    std::printf("\n================================================\n");
    std::printf("通过 %d 项，失败 %d 项\n", g_pass, g_fail);
    std::printf("================================================\n");
    return (g_fail == 0) ? 0 : 1;
}
