#include "App.h"

#include <charconv>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>
#include <opencv2/imgcodecs.hpp>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

// 具体实现类只在这里出现一次 —— 其余所有文件都只依赖 IGazeDetector 接口。
// 想换成 dlib / MediaPipe 版本，改这一行 #include 和下面一处 new 即可。
#include "EyeDetector.h"
// 假检测器：演示 / 无摄像头回归测试（docx 第八节"模拟检测器"）
#include "FakeDetector.h"

namespace {

// 取 exe 所在目录（Windows），用于稳定定位 data/haarcascades，
// 这样无论从哪个工作目录启动都能找到级联文件
std::string executableDir()
{
#ifdef _WIN32
    wchar_t buf[MAX_PATH] = { 0 };
    const DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return std::string();
    std::wstring ws(buf, n);
    const std::wstring::size_type pos = ws.find_last_of(L"\\/");
    if (pos == std::wstring::npos) return std::string();
    ws = ws.substr(0, pos);

    // 用系统 ANSI 代码页转换：OpenCV 的 FileStorage 底层走 fopen，
    // 只认 ANSI 路径（中文目录用 GBK），不能直接塞 UTF-8
    const int len = ::WideCharToMultiByte(CP_ACP, 0, ws.c_str(),
                                          static_cast<int>(ws.size()),
                                          nullptr, 0, nullptr, nullptr);
    if (len <= 0) return std::string();
    std::string out(static_cast<std::size_t>(len), '\0');
    ::WideCharToMultiByte(CP_ACP, 0, ws.c_str(), static_cast<int>(ws.size()),
                          &out[0], len, nullptr, nullptr);
    return out;
#else
    return std::string();
#endif
}

bool cascadeExists(const std::string& dir)
{
    if (dir.empty()) return false;
    return std::ifstream(dir + "/haarcascade_frontalface_alt2.xml").good();
}

} // anonymous namespace

// ---------------------------------------------------------------------------

App::App()
    : mapper_(3, 3)
    , tracker_(600, 3)
    , password_(4)
{
}

App::~App() = default;

std::string App::findCascadeDir()
{
    std::string exeDir = executableDir();
    std::string cands[6];
    int n = 0;
    cands[n++] = "data/haarcascades";
    cands[n++] = "../data/haarcascades";
    cands[n++] = "../../data/haarcascades";
    if (!exeDir.empty()) {
        cands[n++] = exeDir + "/data/haarcascades";
        cands[n++] = exeDir + "/../../data/haarcascades";
    }
    // 最后回落到 OpenCV 安装目录自带的 haarcascades
    const char* envDir = std::getenv("OPENCV_DIR");
    if (envDir) cands[n++] = std::string(envDir) + "/etc/haarcascades";

    for (int i = 0; i < n; ++i)
        if (cascadeExists(cands[i])) return cands[i];
    return std::string();
}

bool App::parseArgs(int argc, char** argv, Options& opt) const
{
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&](const char* what) -> const char* {
            if (i + 1 >= argc) {
                std::cerr << "[ERROR] " << what << " needs a value\n";
                return nullptr;
            }
            return argv[++i];
        };
        if (a == "--camera") {
            const char* v = next("--camera");
            if (!v) return false;
            opt.camera = std::atoi(v);
        } else if (a == "--video") {
            const char* v = next("--video");
            if (!v) return false;
            opt.videoPath = v;
        } else if (a == "--password") {
            const char* v = next("--password");
            if (!v) return false;
            opt.password = v;
        } else if (a == "--hold") {
            const char* v = next("--hold");
            if (!v) return false;
            opt.holdMs = std::atoi(v);
        } else if (a == "--gain") {
            const char* v = next("--gain");
            if (!v) return false;
            opt.gain = std::atof(v);
        } else if (a == "--smooth") {
            const char* v = next("--smooth");
            if (!v) return false;
            opt.smooth = std::atof(v);
        } else if (a == "--dead") {
            const char* v = next("--dead");
            if (!v) return false;
            opt.dead = std::atof(v);
        } else if (a == "--idle") {
            const char* v = next("--idle");
            if (!v) return false;
            opt.idle = std::atof(v);
        } else if (a == "--no-mirror") {
            opt.noMirror = true;
        } else if (a == "--simulate") {
            opt.simulate = true;
        } else if (a == "--headless") {
            opt.headless = true;
        } else if (a == "--password-mode") {
            opt.startPasswordMode = true;
        } else if (a == "--dump-frame") {
            const char* v = next("--dump-frame");
            if (!v) return false;
            opt.dumpFramePath = v;
        } else if (a == "--dump-every") {
            const char* v = next("--dump-every");
            if (!v) return false;
            opt.dumpEvery = std::atoi(v);
        } else if (a == "--dump-ui") {
            opt.dumpUi = true;
        } else if (a == "--fullscreen") {
            opt.fullscreen = true;
        } else if (a == "--calibrate") {
            opt.calibrate = true;
        } else if (a == "--haar") {
            opt.useIris = false;
        } else if (a == "--calib-samples") {
            const char* v = next("--calib-samples");
            if (!v) return false;
            opt.calibSamples = std::atoi(v);
        } else if (a == "--load-calib") {
            const char* v = next("--load-calib");
            if (!v) return false;
            opt.loadCalib = v;
        } else if (a == "--save-calib") {
            const char* v = next("--save-calib");
            if (!v) return false;
            opt.saveCalib = v;
        } else if (a == "--frames") {
            const char* v = next("--frames");
            if (!v) return false;
            const char* end = v + std::strlen(v);
            const auto parsed = std::from_chars(v, end, opt.maxFrames);
            if (parsed.ec != std::errc{} || parsed.ptr != end || opt.maxFrames < 0) {
                std::cerr << "[ERROR] --frames must be a non-negative integer\n";
                return false;
            }
        } else if (a == "--help" || a == "-h") {
            opt.showHelp = true;
        } else {
            std::cerr << "[WARN] unknown arg: " << a << "\n";
        }
    }
    return true;
}

void App::toggleMode()
{
    passwordMode_ = !passwordMode_;
    resetPin();
}

void App::resetPin()
{
    password_.startInput();
    tracker_.reset();
    fullEpochMs_ = -1;
    idleAfterFullMs_ = 0;
}

void App::beginCalibration()
{
    resetPin();
    detector_->setLegacyCalibration(false);
    detector_->setAutoRange(false);
    mapper_.beginCalibration();
    std::cout << "[INFO] 9-point calibration: look at the yellow dot until it moves\n" << std::flush;
}

void App::handleConfirmedZone(GazeZone z)
{
    if (!isZone(z)) return;

    if (!passwordMode_) {
        std::cout << "[GAZE] looking at " << zoneText(z) << std::endl;
        return;
    }

    if (password_.isFull()) {
        std::cout << "[KEY] ignored -- PIN already full, press R to retry\n";
        return;
    }

    const bool full = password_.appendSymbol(z);
    std::cout << "[KEY] len=" << password_.inputLength() << "/" << password_.maxLength();
    if (full)
        std::cout << "  -> " << EyePassword::resultText(password_.evaluate());
    std::cout << std::endl;   // 用 endl 强制 flush：否则重定向到文件时缓冲区会丢日志
}

std::string App::buildStatusLine() const
{
    if (mapper_.isCalibrating())
        return "Mode: CALIBRATION  [C] Cancel  [ESC] Quit";

    std::string s = passwordMode_ ? "Mode: PASSWORD" : "Mode: GAZE DEMO";
    if (passwordMode_ && password_.isFull())
        s += std::string("  >> ") + EyePassword::resultText(password_.evaluate());
    s += "   [C] [M] [R]";
    return s;
}

// ---------------------------------------------------------------------------
//  主循环：只编排高层行为
// ---------------------------------------------------------------------------
int App::run(int argc, char** argv)
{
    Options opt;
    if (!parseArgs(argc, argv, opt)) return 2;

    if (opt.showHelp) {
        std::cout
            << "Usage: EyeGazePassword.exe [options]\n"
            << "  --camera N       使用指定摄像头（默认自动挑选不黑的）\n"
            << "  --video path     改用视频文件（无摄像头时测试流程）\n"
            << "  --password 1234  演示密码（只支持 1~9）\n"
            << "  --hold MS        停留毫秒数算确认（默认 1000）\n"
            << "  --no-mirror      不镜像画面\n"
            << "  --simulate       用假检测器跑一遍（不需要摄像头，演示/回归用）\n"
            << "  --headless       视频或模拟模式不打开窗口，输出帧统计\n"
            << "  --password-mode  启动即进入密码模式\n"
            << "  --calibrate      启动即进入九点标定（E1）\n"
            << "  --haar           使用 Haar 眼框作为旧版对照\n"
            << "  --calib-samples N 每个标定点采样帧数（默认 15）\n"
            << "  --load-calib P   读入已有标定文件\n"
            << "  --save-calib P   标定完成后保存到文件\n"
            << "  --frames N       跑满 N 帧后自动退出（配合 --simulate 做自动化）\n"
            << "  --help           显示本帮助\n";
        return 0;
    }
    if (opt.headless && !opt.simulate && opt.videoPath.empty()) {
        std::cerr << "[ERROR] --headless requires --video or --simulate\n";
        return 2;
    }
    if (!opt.headless && !opt.simulate && opt.videoPath.empty() &&
        !opt.calibrate && opt.loadCalib.empty()) {
        const std::string profile = executableDir() + "/iris-profile.txt";
        if (std::ifstream(profile, std::ios::binary).good()) {
            opt.loadCalib = profile;
            std::cout << "[INFO] loading iris profile: " << profile << '\n' << std::flush;
        } else {
            opt.calibrate = true;
            opt.saveCalib = profile;
            std::cout << "[INFO] no iris profile found; starting nine-point calibration\n" << std::flush;
        }
    }
    if (opt.headless && opt.simulate && opt.maxFrames == 0) {
        if (opt.calibrate) {
            const int samples = opt.calibSamples > 0 ? opt.calibSamples : 15;
            if (samples > 10000) {
                std::cerr << "[ERROR] pass --frames when using more than 10000 samples per point\n";
                return 2;
            }
            opt.maxFrames = samples * mapper_.calibrationTotal();
        } else {
            opt.maxFrames = 300;
        }
    }
    if (opt.password.size() != 4 || !password_.setTargetPasswordDigits(opt.password)) {
        std::cerr << "[ERROR] password must be exactly four digits from 1 to 9\n";
        return 2;
    }

    // ---- 1) 检测器（App 只认 IGazeDetector 接口）----
    bool usesIris = false;
    if (opt.simulate) {
        FakeDetector* fake = new FakeDetector();
        if (opt.calibrate) {
            // 标定需要 9 个点各采够样本：脚本走 9 个格心，每格正好停顿满采样数
            fake->useCalibrationScript();
            fake->setHoldFrames(opt.calibSamples > 0 ? opt.calibSamples : 15);
        }
        detector_.reset(fake);
        detector_->load(std::string());   // 假检测器不需要级联文件
        std::cout << "[INFO] simulate mode: FakeDetector (no camera / no face needed)\n";
    } else {
        EyeDetector* ed = new EyeDetector();
        // 灵敏度参数在"上转型为接口"之前配置好 —— 这样 App 仍然只依赖
        // IGazeDetector 接口，具体实现类的参数细节不外泄
        EyeDetector::CalibParam p = ed->calibParam();
        p.gain        = opt.gain;
        p.smoothAlpha = opt.smooth;
        p.preprocess = 2;
        ed->setCalibParam(p);
        ed->setUseIris(opt.useIris);
        detector_.reset(ed);

        const std::string cascadeDir = findCascadeDir();
        if (cascadeDir.empty() || !detector_->load(cascadeDir)) {
            std::cerr << "[ERROR] cannot load haarcascades.\n"
                      << "        Put xml files under data/haarcascades next to the exe,\n"
                      << "        or set OPENCV_DIR to your OpenCV build folder.\n";
            return 1;
        }
        std::cout << "[INFO] cascades loaded from: " << cascadeDir << "\n";
        usesIris = ed->usesIris();
        std::cout << "[INFO] eye tracking: " << (usesIris ? "eye landmarks + subpixel iris" : "Haar eye boxes") << '\n';
    }

    // ---- 2) 密码业务（只能走 setTargetPasswordDigits 这一个写入口）----
    password_.startInput();
    passwordMode_ = opt.startPasswordMode;   // --password-mode 时启动即进入密码模式

    // ---- 3) 时序跟踪参数 ----
    tracker_.setRequiredHoldMs(static_cast<std::uint64_t>(opt.holdMs > 0 ? opt.holdMs : 1000));
    tracker_.setConfirmFrames(3);

    // 映射边界与待机区（灵敏度相关，真机上调出来的默认值）
    mapper_.setDeadZone(opt.dead);
    mapper_.setIdleZone(opt.idle);
    mapper_.setIrisCoordinates(usesIris);

    // ---- 3b) E1 九点标定 ----
    mapper_.setSamplesPerAnchor(opt.calibSamples > 0 ? opt.calibSamples : 15);
    if (opt.calibrate || !opt.loadCalib.empty()) {
        // 关键：标定期间必须关掉"自动量程"。
        // 否则归一化基准在标定过程中持续漂移，同一个眼位在不同点算出不同数值，
        // 锚点之间不可比，单调性检查必然失败（真机上正是这样失败的）。
        detector_->setAutoRange(false);
        std::cout << "[INFO] auto-range disabled (calibrated mapping in use)\n" << std::flush;
    }
    if (!opt.loadCalib.empty()) {
        if (mapper_.loadCalibration(opt.loadCalib, usesIris)) {
            detector_->setLegacyCalibration(mapper_.usesLegacyCalibration());
            std::cout << "[INFO] calibration loaded: " << opt.loadCalib << "\n" << std::flush;
        } else {
            detector_->setAutoRange(true);
            std::cout << "[WARN] cannot load calibration file: " << opt.loadCalib << "\n" << std::flush;
            if (!opt.headless && !opt.simulate && opt.videoPath.empty()) {
                std::cout << "[INFO] calibration profile rejected; restarting nine-point calibration\n" << std::flush;
                opt.calibrate = true;
                opt.saveCalib = opt.loadCalib;
                opt.loadCalib.clear();
            }
        }
    }
    if (opt.calibrate) {
        beginCalibration();
    }

    // ---- 4) 图像源 ----
    source_.setMirror(!opt.noMirror);
    bool opened = false;
    if (opt.simulate) {
        opened = true;                       // 模拟模式不需要真实图像源
    } else if (!opt.videoPath.empty()) {
        opened = source_.openFile(opt.videoPath);
    } else {
        int cam = opt.camera;
        if (cam < 0) cam = EyeFrameSource::autoPickCamera();
        opened = source_.openCamera(cam);
    }
    if (!opened) {
        std::cerr << "[ERROR] cannot open camera/video. Try: --camera 1  or  --video data\\test.avi\n";
        return 1;
    }
    std::cout << "[INFO] using " << (opt.simulate ? std::string("simulated frames")
                                                  : source_.describe()) << "\n";

    // ---- 5) 界面 ----
    const std::string winTitle = "EyeGazePassword";
    if (!opt.headless) {
        ui_.open(winTitle);
        if (opt.fullscreen) ui_.setFullscreen(true);
        ui_.logWindowRect("after-open");
    }

    using clock = std::chrono::steady_clock;
    const clock::time_point t0 = clock::now();

    // 截图路径兜底：cv::imwrite 遇到没有扩展名的路径会抛异常（实测崩过一次），
    // 所以统一在这里补 .png，并把它当作"基名"给周期诊断图用
    const std::string dumpBase = [](std::string p) -> std::string {
        const std::string::size_type dot   = p.find_last_of('.');
        const std::string::size_type slash = p.find_last_of("\\/");
        const bool hasExt = (dot != std::string::npos) &&
                            (slash == std::string::npos || dot > slash);
        return hasExt ? p.substr(0, dot) : p;
    }(opt.dumpFramePath);
    const std::string confirmDump = dumpBase.empty() ? std::string() : dumpBase + ".png";

    cv::Mat frame;
    if (opt.simulate) frame = cv::Mat(480, 640, CV_8UC3, cv::Scalar(28, 28, 28));

    int  frameCount = 0;
    int faceFrames = 0;
    int gazeFrames = 0;
    int selectionCount = 0;
    constexpr std::uint64_t settleMs = 750;
    std::uint64_t targetSinceMs = 0;
    std::uint64_t previousSampleMs = 0;
    std::uint64_t lastAimedMs = 0;
    bool sampling = false;
    bool running = true;
    while (running && (opt.maxFrames <= 0 || frameCount < opt.maxFrames)) {
        if (!opt.simulate) {
            if (!source_.grabFrame(frame)) break;
        }
        const auto nowMs = opt.simulate ? static_cast<std::uint64_t>(frameCount) * 33
                         : source_.isFileSource() ? source_.playbackTimeMs(frameCount)
                         : static_cast<std::uint64_t>(
                               std::chrono::duration_cast<std::chrono::milliseconds>(clock::now() - t0).count());
        ++frameCount;

        // --- 高层流水线：检测 → 映射 → 时序判定 ---
        GazePoint gp;
        const bool eyeValid = detector_->detectGaze(frame, gp);
        if (detector_->faceVisible()) ++faceFrames;
        if (eyeValid && !gp.degraded) ++gazeFrames;

        GazeZone    zone = GazeZone::NONE;
        TrackStatus st   = TrackStatus::IDLE;

        if (mapper_.isCalibrating()) {
            // 标定模式：只采集注视样本，不做分区映射与停留判定
            // 只采可信样本：丢检保持值（degraded）不参与标定
            const bool ready = opt.simulate || nowMs - targetSinceMs >= settleMs;
            const bool usable = ready && eyeValid && !gp.degraded;
            if (sampling && !opt.simulate && nowMs - previousSampleMs > 380) {
                mapper_.retryCurrentTarget();
                targetSinceMs = nowMs;
                sampling = false;
            } else if (usable && mapper_.feedCalibrationSample(gp)) {
                targetSinceMs = nowMs;
                sampling = false;
                std::cout << "[CALIB] point " << mapper_.calibrationDone()
                          << "/" << mapper_.calibrationTotal() << " done\n" << std::flush;
                tracker_.reset();
            } else if (usable) {
                sampling = true;
                previousSampleMs = nowMs;
            }
            if (mapper_.calibrationDone() >= mapper_.calibrationTotal()) {
                const bool ok = mapper_.applyCalibration();   // 内部会退出标定态
                if (ok) {
                    std::cout << "[CALIB] applied OK -- gaze mapping updated\n"
                              << "        " << mapper_.calibrationSummary() << "\n" << std::flush;
                    if (!opt.saveCalib.empty()) {
                        if (mapper_.saveCalibration(opt.saveCalib, usesIris))
                            std::cout << "[CALIB] saved to " << opt.saveCalib << "\n" << std::flush;
                        else
                            std::cout << "[CALIB] save FAILED: " << opt.saveCalib << "\n" << std::flush;
                    }
                } else {
                    // 标定失败：恢复自动量程，保证程序仍然可用（不会变成不可用状态）
                    detector_->setLegacyCalibration(mapper_.usesLegacyCalibration());
                    detector_->setAutoRange(!mapper_.isCalibrated());
                    std::cout << "[CALIB] FAILED: targets too close, noisy, or in the wrong order.\n"
                              << "        anchors: " << mapper_.calibrationReport() << "\n"
                              << "        -> previous mapping restored; press C to retry\n"
                              << std::flush;
                }
                tracker_.reset();
            }
        } else {
            // 虹膜坐标只有完成个体标定后才可用于眼控录入。
            const bool canSelect = eyeValid && (!usesIris || mapper_.isCalibrated());
            zone = canSelect ? mapper_.mapToZone(gp) : GazeZone::NONE;
            const bool aiming = canSelect && !gp.degraded && isZone(zone);
            if (aiming) lastAimedMs = nowMs;
            // 短暂落入两个锚点之间时暂停进度，稳定离开后再释放当前格。
            const bool briefUncertain = usesIris && canSelect && !isZone(zone) &&
                isZone(tracker_.getCurrentZone()) && nowMs - lastAimedMs <= 140;
            st = tracker_.update(briefUncertain ? tracker_.getCurrentZone() : zone,
                                 canSelect, nowMs, !gp.degraded && !briefUncertain);

            if (st == TrackStatus::SELECT_CONFIRMED) {
                ++selectionCount;
                handleConfirmedZone(tracker_.getConfirmedZone());
            }

            // PIN 输满后自动清空：看别处 2 秒，或者结果已显示 6 秒。
            // 不依赖键盘 R，因为 OpenCV 窗口没拿到焦点时 waitKey 收不到键。
            if (passwordMode_ && password_.isFull()) {
                if (fullEpochMs_ < 0) fullEpochMs_ = static_cast<std::int64_t>(nowMs);

                const int dt = (lastNowMs_ != 0 && nowMs > lastNowMs_)
                             ? static_cast<int>(nowMs - lastNowMs_) : 0;
                if (st == TrackStatus::IDLE || st == TrackStatus::LOST_EYE)
                    idleAfterFullMs_ += dt;
                else
                    idleAfterFullMs_ = 0;

                const int sinceFull = (nowMs > static_cast<std::uint64_t>(fullEpochMs_))
                                    ? static_cast<int>(nowMs - static_cast<std::uint64_t>(fullEpochMs_))
                                    : 0;

                if (idleAfterFullMs_ >= 2000 || sinceFull >= 6000) {
                    // 自动清空不解除本格的防连发，直到视线实际离开。
                    password_.startInput();
                    fullEpochMs_ = -1;
                    idleAfterFullMs_ = 0;
                    std::cout << "[INFO] PIN auto-cleared -- ready for next try\n" << std::flush;
                }
            } else {
                idleAfterFullMs_ = 0;
                fullEpochMs_     = -1;
            }
        }
        lastNowMs_ = nowMs;

        if (opt.headless && dumpBase.empty()) continue;

        // --- 渲染 ---
        cv::Mat canvas = frame.clone();
        detector_->paintTrace(canvas);      // 检测器自绘，坐标不外泄
        if (canvas.rows < 480) {
            const double scale = 480.0 / canvas.rows;
            cv::resize(canvas, canvas, cv::Size(), scale, scale, cv::INTER_LINEAR);
        }

        UIState us;
        us.passwordMode  = passwordMode_;
        // 高亮显示本帧有效的注视分区。停留确认仍由 tracker 决定，
        // 这里只修复密码模式下 tracker 短暂重置时高亮消失的问题。
        us.aimingZone    = isZone(zone) ? zone : tracker_.getCurrentZone();
        us.holdProgress  = tracker_.holdProgress();
        us.confirmedZone = (st == TrackStatus::SELECT_CONFIRMED)
                         ? tracker_.getConfirmedZone() : GazeZone::NONE;
        us.pinMask       = password_.maskedInput();
        us.statusLine    = buildStatusLine();
        if (usesIris && !mapper_.isCalibrated() && !mapper_.isCalibrating() && !password_.isFull()) {
            if (!detector_->faceVisible())
                us.statusLine = "NO FACE -- move whole face into camera view";
            else if (detector_->statusText().find("eyes=2 pupil=2") == std::string::npos)
                us.statusLine = "Face found -- keep both eyes and chin visible";
            else
                us.statusLine = "Face and eyes found. Press C to calibrate gaze selection.";
        }
        if (mapper_.calibrationFailed())
            us.statusLine = "Calibration failed: keep still, follow dot, press C to retry";
        us.calibrating   = mapper_.isCalibrating();
        us.calibTarget   = mapper_.calibrationTarget();
        us.calibDone     = mapper_.calibrationDone();
        us.calibTotal    = mapper_.calibrationTotal();
        us.calibProgress = mapper_.calibrationProgress();
        us.faceFound     = detector_->faceVisible();

        char dbg[160];
        std::snprintf(dbg, sizeof(dbg), "gaze=(%.2f,%.2f)  zone=%s  state=%s  %s",
                      gp.x, gp.y, zoneText(zone), trackStatusText(st),
                      detector_->statusText().c_str());
        us.debugLine = dbg;

        // 每 30 帧往控制台打一行检测状态，便于远程/日志排查
        if (!opt.headless && frameCount % 30 == 0) {
            if (!passwordMode_) std::cout << "[TRACE] " << dbg << std::endl;
            if (frameCount == 30) ui_.logWindowRect("frame30");
        }

        ui_.render(canvas, us);

        // 截图（每次确认选中时存一张，最后一张即"输对了/输错了"那一帧）
        if (!confirmDump.empty() && st == TrackStatus::SELECT_CONFIRMED)
            cv::imwrite(confirmDump, canvas);
        // 周期诊断图：存【未经任何绘制】的原始帧，
        // 否则九宫格和数字会盖在脸上，拿去调参等于喂了涂鸦图
        if (opt.dumpEvery > 0 && !dumpBase.empty() && (frameCount % opt.dumpEvery) == 0) {
            char p[512];
            std::snprintf(p, sizeof(p), "%s_%04d.png", dumpBase.c_str(), frameCount);
            // 标定期间存"带引导层"的画面（能看到黄色光点），否则存干净的原始帧
            cv::imwrite(p, (opt.dumpUi || mapper_.isCalibrating()) ? canvas : frame);
        }

        // --- 事件处理 ---
        // 摄像头模式用 10ms：实测 waitKey 太短（试过 1ms）时 Windows 窗口收不到
        // 重绘消息，画面会变成一片空白 —— 真机上用户就是这个现象。
        // 10ms 已经足够跑 ~50fps，比最初的 30ms 仍快很多。
        // 模拟模式：假检测器的停留是按"帧数"写的，必须给足节拍，否则 600ms 判定永远到不了
        if (opt.headless) continue;
        const UIEvent ev = ui_.pollAction(opt.simulate ? 30 : 10);
        switch (ev.action) {
        case UIAction::QUIT:        running = false; break;
        case UIAction::TOGGLE_MODE:
            if (!mapper_.isCalibrating()) toggleMode();
            break;
        case UIAction::RESET_PIN:
            if (!mapper_.isCalibrating()) resetPin();
            break;
        case UIAction::CALIBRATE:
            if (opt.simulate) break;
            if (mapper_.isCalibrating()) {
                mapper_.cancelCalibration();
                sampling = false;
                detector_->setLegacyCalibration(mapper_.usesLegacyCalibration());
                detector_->setAutoRange(!mapper_.isCalibrated());
            } else {
                beginCalibration();
                targetSinceMs = nowMs;
            }
            break;
        case UIAction::ABOUT:
            std::cout << "[INFO] EyeGazePassword -- gaze zone sequence password.\n"
                      << "       Hold gaze on a cell for " << opt.holdMs
                      << " ms to select it.\n";
            break;
        case UIAction::NONE:        break;
        }

        // 键盘数字直输：与眼控共用 handleConfirmedZone 同一个入口
        if (ev.digit >= 1 && ev.digit <= 9 && passwordMode_ && !mapper_.isCalibrating())
            handleConfirmedZone(static_cast<GazeZone>(ev.digit - 1));
    }

    ui_.close();
    source_.close();
    if (opt.headless) {
        std::cout << "[SUMMARY] frames=" << frameCount << " face_frames=" << faceFrames
                  << " reliable_gaze_frames=" << gazeFrames << " selections=" << selectionCount << '\n';
        if (opt.calibrate && (mapper_.isCalibrating() || mapper_.calibrationFailed())) {
            std::cerr << "[ERROR] calibration did not finish successfully\n";
            return 1;
        }
    }
    if (frameCount == 0) {
        std::cerr << "[ERROR] no frames could be read\n";
        return 1;
    }
    return 0;
}
