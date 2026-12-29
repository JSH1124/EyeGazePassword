// UIProvider 渲染测试：不需要窗口 / 摄像头，直接验证两种状态的界面输出
//   A) 检到人脸：正常宫格 + 状态栏
//   B) 没检到人脸：取景引导框 + 大号提示
#include <cstdio>
#include <opencv2/core.hpp>
#include <opencv2/imgcodecs.hpp>

#include "../src/UIProvider.h"

int main()
{
    UIProvider ui;   // 不调用 open()，render 不依赖窗口

    // A) 正常状态：5 号格正在注视
    {
        cv::Mat canvas(480, 640, CV_8UC3, cv::Scalar(45, 45, 45));
        UIState st;
        st.faceFound     = true;
        st.passwordMode  = true;
        st.aimingZone    = GazeZone::ZONE_4;
        st.holdProgress  = 0.62;
        st.pinMask       = "**__";
        st.statusLine    = "Mode: PASSWORD   [M] [R] [ESC]";
        st.debugLine     = "gaze=(0.02,-0.01) zone=5 state=GAZING eyes=2 pupil=2";
        ui.render(canvas, st);
        cv::imwrite("ui_state_normal.png", canvas);
        std::printf("saved ui_state_normal.png\n");
    }

    // B) 没检到人脸：应出现取景引导框与大号提示
    {
        cv::Mat canvas(480, 640, CV_8UC3, cv::Scalar(45, 45, 45));
        UIState st;
        st.faceFound     = false;
        st.pinMask       = "____";
        st.statusLine    = "Mode: GAZE DEMO   [M] [R] [ESC]";
        st.debugLine     = "gaze=(0.00,0.00) zone=- state=LOST_EYE no face";
        ui.render(canvas, st);
        cv::imwrite("ui_state_noface.png", canvas);
        std::printf("saved ui_state_noface.png\n");
    }

    // C) 标定引导状态
    {
        cv::Mat canvas(480, 640, CV_8UC3, cv::Scalar(45, 45, 45));
        UIState st;
        st.faceFound   = true;
        st.calibrating = true;
        st.calibTarget = GazeZone::ZONE_1;
        st.calibDone   = 2;
        st.calibTotal  = 9;
        st.pinMask     = "____";
        st.statusLine  = "Mode: CALIBRATION  --  look at the yellow dot   [ESC] quit";
        st.debugLine   = "gaze=(0.00,-0.07) zone=- state=IDLE";
        ui.render(canvas, st);
        cv::imwrite("ui_state_calibration.png", canvas);
        std::printf("saved ui_state_calibration.png\n");
    }

    std::printf("=== UI RENDER TEST DONE ===\n");
    return 0;
}
