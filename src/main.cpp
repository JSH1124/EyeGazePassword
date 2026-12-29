// ============================================================================
//  main.cpp —— 只剩一行有效的入口
// ----------------------------------------------------------------------------
//  原先 demo 的 main.cpp 有 354 行：既管采集、又管检测、又管九宫格、又管
//  计时防抖、又管密码、还挂 Win32 菜单 —— 典型的"上帝函数"。
//  重构后这些职责分别落到 EyeFrameSource / EyeDetector / GazeMapper /
//  GazeStateTracker / EyePassword / UIProvider 里，main 只剩转发。
// ============================================================================
#include "App.h"

int main(int argc, char** argv)
{
    App app;
    return app.run(argc, argv);
}
