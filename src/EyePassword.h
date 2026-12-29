// ============================================================================
//  EyePassword.h —— 密码业务核心类（最高层业务抽象）
// ----------------------------------------------------------------------------
//  封装不变性（老师 docx 第七节第 4 条）：
//    * targetPwd_ / inputPwd_ 是 private，**没有任何接口能把它们整体读出去**；
//    * 想改参考密码，只能走 setTargetPassword() / setTargetPasswordDigits()；
//    * 想改输入序列，只能走 appendSymbol()，从而保证"长度合法、只增不改"；
//    * 对外只能拿到 maskedInput()（'*' 与 '_'），连输入内容都不泄露。
//
//  这比 demo 的 PasswordGate 严格：demo 提供 entered() 直接返回明文输入串。
// ============================================================================
#pragma once

#include <cstddef>
#include <string>
#include <vector>
#include "GazeTypes.h"

class EyePassword
{
public:
    // 校验三态：UI 需要区分"还没输完"和"输错了"
    enum class Result
    {
        NOT_READY,   // 还没输满
        GRANTED,     // 正确
        DENIED       // 错误
    };

    explicit EyePassword(std::size_t maxLen = 4);

    // ---- 行为抽象：录入生命周期 ----
    void startInput();                  // 开始一轮录入（清空输入并进入录入态）
    bool appendSymbol(GazeZone z);      // 追加一位；返回 true 表示刚好填满
    void resetInput();                  // 清空输入

    // ---- 行为抽象：校验 ----
    Result evaluate() const;            // 三态结果
    bool   verify() const;              // 老师 docx 的签名，等价于 evaluate()==GRANTED

    // ---- 行为抽象：设置参考密码（唯一的写入口）----
    void setTargetPassword(const std::vector<GazeZone>& pwd);
    bool setTargetPasswordDigits(const std::string& digits);  // "1234" -> ZONE_0..ZONE_3

    // ---- 只读查询（只暴露长度与掩码，不暴露内容）----
    std::string maskedInput() const;
    std::size_t inputLength() const;
    std::size_t maxLength() const;
    bool        isFull() const;
    bool        hasTarget() const;

    static const char* resultText(Result r);

private:
    PasswordSequence targetPwd_;
    PasswordSequence inputPwd_;
    std::size_t      maxLen_;
    bool             inputting_ = false;
};
