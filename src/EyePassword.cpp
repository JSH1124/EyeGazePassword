#include "EyePassword.h"

EyePassword::EyePassword(std::size_t maxLen)
    : maxLen_(maxLen > 0 ? maxLen : 4)
{
}

void EyePassword::startInput()
{
    inputPwd_.clear();
    inputting_ = true;
}

void EyePassword::resetInput()
{
    inputPwd_.clear();
}

bool EyePassword::appendSymbol(GazeZone z)
{
    if (!isZone(z))          return false;   // 非法符号直接丢弃
    if (inputPwd_.size() >= maxLen_) return false;   // 已满，不能再追加
    inputPwd_.push(z);
    return inputPwd_.size() >= maxLen_;
}

EyePassword::Result EyePassword::evaluate() const
{
    if (inputPwd_.size() < maxLen_) return Result::NOT_READY;
    if (!hasTarget())               return Result::NOT_READY;
    return (inputPwd_ == targetPwd_) ? Result::GRANTED : Result::DENIED;
}

bool EyePassword::verify() const
{
    return evaluate() == Result::GRANTED;
}

void EyePassword::setTargetPassword(const std::vector<GazeZone>& pwd)
{
    targetPwd_.clear();
    for (GazeZone z : pwd) targetPwd_.push(z);
    maxLen_ = targetPwd_.size() > 0 ? targetPwd_.size() : maxLen_;
    inputPwd_.clear();
    inputting_ = false;
}

bool EyePassword::setTargetPasswordDigits(const std::string& digits)
{
    std::vector<GazeZone> v;
    v.reserve(digits.size());
    for (char c : digits) {
        if (c < '1' || c > '9') return false;          // 只支持 1~9
        v.push_back(static_cast<GazeZone>(c - '1'));
    }
    if (v.empty()) return false;
    setTargetPassword(v);
    return true;
}

std::string EyePassword::maskedInput() const
{
    return inputPwd_.mask(maxLen_);
}

std::size_t EyePassword::inputLength() const
{
    return inputPwd_.size();
}

std::size_t EyePassword::maxLength() const
{
    return maxLen_;
}

bool EyePassword::isFull() const
{
    return inputPwd_.size() >= maxLen_;
}

bool EyePassword::hasTarget() const
{
    return !targetPwd_.empty();
}

const char* EyePassword::resultText(Result r)
{
    switch (r) {
    case Result::NOT_READY: return "INPUTTING";
    case Result::GRANTED:   return "ACCESS GRANTED";
    case Result::DENIED:    return "WRONG PASSWORD";
    }
    return "?";
}
