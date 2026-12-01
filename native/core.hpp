#pragma once
#include "vendor/json.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <stdexcept>
#include <string>
#include <vector>
namespace tomato
{
using json = nlohmann::json;
enum class Phase
{
    Focus,
    Short,
    Long
};
inline const std::vector<std::string> scenes = {"Plant", "Dance", "Eyes", "Move", "Calm", "None"};
inline int integer(const json &j, const char *k, int fallback, int low, int high)
{
    auto p = j.find(k);
    if (p == j.end() || !p->is_number_integer())
        return fallback;
    return static_cast<int>(std::clamp(p->get<long long>(), (long long)low, (long long)high));
}
inline bool boolean(const json &j, const char *k, bool fallback)
{
    auto p = j.find(k);
    return p != j.end() && p->is_boolean() ? p->get<bool>() : fallback;
}
inline std::string str(const json &j, const char *k, std::string fallback = "")
{
    auto p = j.find(k);
    return p != j.end() && p->is_string() ? p->get<std::string>() : fallback;
}
struct Settings
{
    int focus = 25, shortBreak = 5, longBreak = 15, interval = 4;
    bool sound = true, autoBreak = true, autoFocus = true, strict = true, reminder = true;
    std::string scene = "Plant", task;
    bool forced() const
    {
        return strict && scene != "None";
    }
    bool autoStart(Phase p) const
    {
        return p == Phase::Focus ? autoBreak || forced() : autoFocus;
    }
    double duration(Phase p) const
    {
        return 60.0 * (p == Phase::Focus ? focus : p == Phase::Short ? shortBreak : longBreak);
    }
    void read(const json &j)
    {
        focus = integer(j, "Focus", 25, 1, 180);
        shortBreak = integer(j, "ShortBreak", 5, 1, 60);
        longBreak = integer(j, "LongBreak", 15, 1, 120);
        interval = integer(j, "Interval", 4, 2, 12);
        sound = boolean(j, "Sound", true);
        autoBreak = boolean(j, "AutoBreak", true);
        autoFocus = boolean(j, "AutoFocus", true);
        strict = boolean(j, "StrictRest", true);
        reminder = boolean(j, "BreakWindow", true);
        scene = str(j, "RestScene", "Plant");
        if (std::find(scenes.begin(), scenes.end(), scene) == scenes.end())
            scene = "Plant";
        task = str(j, "Task");
    }
    json write() const
    {
        return {{"Focus", focus},
                {"ShortBreak", shortBreak},
                {"LongBreak", longBreak},
                {"Interval", interval},
                {"Sound", sound},
                {"AutoBreak", autoBreak},
                {"AutoFocus", autoFocus},
                {"StrictRest", strict},
                {"BreakWindow", reminder},
                {"RestScene", scene},
                {"Task", task}};
    }
};
struct Timer
{
    Phase phase = Phase::Focus;
    bool running = false;
    double remaining = 1500, duration = 1500, deadline = 0;
    int completed = 0;
    void select(Phase p, double seconds)
    {
        phase = p;
        remaining = duration = seconds;
        running = false;
    }
    void start(double now)
    {
        if (!running)
        {
            deadline = now + remaining;
            running = true;
        }
    }
    bool tick(double now)
    {
        if (!running)
            return false;
        remaining = std::max(0.0, deadline - now);
        if (remaining > 0)
            return false;
        running = false;
        if (phase == Phase::Focus)
            ++completed;
        return true;
    }
    bool pause(double now)
    {
        if (!running)
            return false;
        if (tick(now))
            return true;
        running = false;
        return false;
    }
    Phase next(int interval) const
    {
        return phase == Phase::Focus ? (completed % std::max(1, interval) == 0 ? Phase::Long : Phase::Short)
                                     : Phase::Focus;
    }
};
inline void normalize(json &data, Settings &s)
{
    if (!data.is_object())
        throw std::runtime_error("invalid data root");
    for (const auto *key : {"Sessions", "Harvests"})
    {
        if (!data.contains(key) || data[key].is_null())
            data[key] = json::array();
        else if (!data[key].is_array())
            throw std::runtime_error("invalid records");
    }
    if (data.contains("Settings") && !data["Settings"].is_object() && !data["Settings"].is_null())
        throw std::runtime_error("invalid settings");
    s.read(data.value("Settings", json::object()).is_object() ? data["Settings"] : json::object());
    if (integer(data, "SettingsVersion", 0, 0, 100) < 1)
    {
        s.autoBreak = s.autoFocus = true;
    }
    data["SettingsVersion"] = 1;
    data["Settings"] = s.write();
}
inline std::string csv(std::string s)
{
    auto first = s.find_first_not_of(" \t\r\n");
    if (first != s.npos && std::string("=+-@").find(s[first]) != std::string::npos)
        s = "'" + s;
    std::string out = "\"";
    for (char c : s)
    {
        out += c;
        if (c == '\"')
            out += '\"';
    }
    return out + "\"";
}
struct Guidance
{
    std::wstring title, text, note;
};
inline Guidance guidance(const std::string &scene, double t)
{
    if (scene == "Eyes")
    {
        if (t < 10)
            return {L"先把视线移开屏幕", L"选一个约 6 米外的真实物体，窗外或房间远端都可以。",
                    L"接下来的提示很少，不必盯着小番茄。"};
        if (t < 35)
            return {L"看看远处 · 至少 20 秒", L"目光自然地落在远处，不用用力聚焦。",
                    L"看真实的远处，而不是屏幕中的风景。"};
        if (t < 50)
            return {L"轻轻眨眨眼", L"自然、缓慢地眨几次眼，放松眼周。", L"不揉眼，不按压眼球，不用用力闭眼。"};
        return {L"继续让眼睛歇一会儿", L"可以舒适地闭目片刻，或继续望向远处。", L"倒计时结束后会自动返回。"};
    }
    if (scene == "Move")
    {
        if (t < 10)
            return {L"先坐稳，双脚放平", L"选择稳固无轮的椅子，坐在舒服的位置，正常呼吸。",
                    L"只在舒适范围内活动；不适就停做。"};
        if (t < 30)
            return {L"轻轻活动肩膀", L"缓慢向后绕肩几次，再让肩膀自然落下。", L"动作小一点，不大幅绕颈。"};
        if (t < 50)
            return {L"让脚踝动一动", L"坐稳后，一只脚稍离地，缓慢勾脚、绷脚，再换另一侧。",
                    L"有疼痛或头晕就停止，安静休息也算完成。"};
        return {L"回到舒服的姿势", L"双脚放稳，松开双手，接下来安静休息。", L"不必连续运动整个休息时间。"};
    }
    if (t < 15)
        return {L"放下手里的事情", L"找个舒服的坐姿，让肩膀和双手放松。", L"这段时间没有任务需要完成。"};
    return {L"按自己的节奏，自然呼吸", L"不用屏息，也不必刻意深呼吸；舒服就好。",
            L"可以闭目休息，无需跟随图像调整呼吸。"};
}
} // namespace tomato
