// Linux test harness: runs the real app logic and renderer headlessly, drives it with a
// script of button presses and saves screenshots. Video comes from a fake player that
// produces NV12 test frames, so the frame conversion path is exercised too.
//
// usage: playlet-linux "wait:4000 shot:home down right cross wait:5000 shot:player ..."
#include <chrono>
#include <cmath>
#include <cstdio>
#include <sstream>
#include <thread>
#include <unistd.h>
#include <vector>

#include "../../app/app.h"
#include "../../core/http.h"
#include "../../core/log.h"
#include "../../core/storage.h"
#include "../../core/util.h"
#include "../../ui/parallel.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "../../../third_party/stb/stb_image_write.h"

class FakePlayer : public Player
{
public:
    void Open(const PlaySource& src) override
    {
        duration_ = src.durationMs > 0 ? src.durationMs : 60000;
        position_ = src.startMs;
        openedAt_ = util::NowMs();
        Log("fake player: %s", src.muxedUrl.empty() ? "separate video+audio" : "single file");
        y_.resize(640 * 368);
        uv_.resize(640 * 184);
    }
    void Update() override
    {
        int64_t now = util::NowMs();
        if (state_ == State::Loading && now - openedAt_ > 800)
        {
            state_ = State::Playing;
            last_ = now;
        }
        if (state_ == State::Playing)
        {
            position_ += (now - last_) * speed_ / 100;
            if (position_ >= duration_)
            {
                position_ = duration_;
                state_ = State::Ended;
            }
        }
        last_ = now;
    }
    State GetState() const override { return state_; }
    std::string GetError() const override { return ""; }
    int64_t PositionMs() override { return position_; }
    void Pause() override
    {
        if (state_ == State::Playing)
            state_ = State::Paused;
    }
    void Resume() override
    {
        if (state_ == State::Paused)
            state_ = State::Playing;
    }
    void Seek(int64_t ms) override { position_ = ms; }
    void SetMuted(bool m) override { Log("fake player muted=%d", m); }
    bool SetSpeed(int percent) override
    {
        Log("fake player speed=%d%%", percent);
        speed_ = percent;
        return true;
    }
    bool NextFrame(VideoFrame& out) override
    {
        if (state_ != State::Playing && state_ != State::Paused)
            return false;
        int64_t now = util::NowMs();
        if (now - lastFrame_ < 33)
            return false;
        lastFrame_ = now;
        // colour bars + a moving white bar
        int phase = (int)(position_ / 20) % 640;
        for (int y = 0; y < 360; y++)
            for (int x = 0; x < 640; x++)
                y_[y * 640 + x] = (uint8_t)(abs(x - phase) < 8 ? 235 : 40 + (x * 180 / 640));
        for (int y = 0; y < 180; y++)
            for (int x = 0; x < 640; x += 2)
            {
                uv_[y * 640 + x] = (uint8_t)(64 + y);
                uv_[y * 640 + x + 1] = (uint8_t)(200 - x / 4);
            }
        out.y = y_.data();
        out.uv = uv_.data();
        out.yPitch = 640;
        out.uvPitch = 640;
        out.width = 640;
        out.height = 360;
        return true;
    }

private:
    State state_ = State::Loading;
    int64_t duration_ = 0, position_ = 0, openedAt_ = 0, last_ = 0, lastFrame_ = 0;
    int speed_ = 100;
    std::vector<uint8_t> y_, uv_;
};

class LinuxPlatform : public Platform
{
public:
    std::string keyboardText = "lofi hip hop";
    std::unique_ptr<Player> CreatePlayer() override { return std::unique_ptr<Player>(new FakePlayer()); }
    void StartKeyboard(const std::string& title, const std::string& initial) override { opened_ = util::NowMs(); }
    int PollKeyboard(std::string& text) override
    {
        if (util::NowMs() - opened_ < 300)
            return 0;
        text = keyboardText;
        return 1;
    }
    std::string AssetPath(const std::string& name) override { return "assets/" + name; }

private:
    int64_t opened_ = 0;
};

static void SavePng(const std::vector<uint32_t>& px, int w, int h, const std::string& path)
{
    std::vector<uint8_t> rgb((size_t)w * h * 3);
    for (size_t i = 0; i < (size_t)w * h; i++)
    {
        rgb[i * 3] = (px[i] >> 16) & 0xFF;
        rgb[i * 3 + 1] = (px[i] >> 8) & 0xFF;
        rgb[i * 3 + 2] = px[i] & 0xFF;
    }
    stbi_write_png(path.c_str(), w, h, 3, rgb.data(), w * 3);
    printf("saved %s\n", path.c_str());
}

static bool ParseButton(const std::string& s, Button& b)
{
    static const std::pair<const char*, Button> names[] = {
        {"up", Button::Up}, {"down", Button::Down}, {"left", Button::Left}, {"right", Button::Right}, {"cross", Button::Cross}, {"circle", Button::Circle}, {"square", Button::Square}, {"triangle", Button::Triangle}, {"l1", Button::L1}, {"r1", Button::R1}, {"l2", Button::L2}, {"r2", Button::R2}, {"options", Button::Options}, {"touchpad", Button::TouchPad},
    };
    for (const auto& n : names)
        if (s == n.first)
        {
            b = n.second;
            return true;
        }
    return false;
}

int main(int argc, char** argv)
{
    const int W = 1920, H = 1080;
    storage::SetDataDir("./build/linux/data");
    LogInit(storage::PathFor("log.txt"));
    HttpInit();
    parallel::Init(3);
    LinuxPlatform platform;
    App app(&platform, W, H);
    if (!app.Init())
        return 1;
    std::vector<uint32_t> pixels((size_t)W * H);
    Canvas canvas(pixels.data(), W, H, W);

    std::string script = argc > 1 ? argv[1] : "wait:5000 shot:home";
    std::istringstream in(script);
    std::string step;
    double drawMsTotal = 0;
    int draws = 0;
    auto run = [&](int64_t ms) {
        int64_t end = util::NowMs() + ms;
        while (util::NowMs() < end)
        {
            if (app.Update(util::NowMs()))
            {
                auto t0 = std::chrono::steady_clock::now();
                app.Draw(canvas);
                drawMsTotal += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                draws++;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
        }
    };
    while (in >> step)
    {
        Button b;
        if (step.rfind("wait:", 0) == 0)
            run(atoi(step.c_str() + 5));
        else if (step.rfind("shot:", 0) == 0)
        {
            run(50);
            app.Draw(canvas);
            SavePng(pixels, W, H, "build/linux/" + step.substr(5) + ".png");
        }
        else if (step.rfind("type:", 0) == 0)
            platform.keyboardText = step.substr(5);
        else if (ParseButton(step, b))
        {
            app.OnButton(b);
            run(250);
        }
        else
            printf("unknown step %s\n", step.c_str());
    }
    printf("average draw %.1f ms over %d draws\n", draws ? drawMsTotal / draws : 0.0, draws);
    fflush(stdout);
    _exit(0); // worker threads are detached and still waiting; skip static destructors

}
