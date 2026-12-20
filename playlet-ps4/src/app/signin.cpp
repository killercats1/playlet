// Sign in with a code: the console shows a short code, the person enters it at the address
// shown on their phone or computer, and this screen notices when that's done.
#include <cstring>

#include "../core/auth.h"
#include "../core/log.h"
#include "../core/util.h"
#include "screens.h"
#include "tasks.h"

SignInScreen::SignInScreen(App* app) : Screen(app)
{
    status_ = "Getting a code\xE2\x80\xA6";
}

void SignInScreen::RequestCode()
{
    busy_ = true;
    code_.clear();
    error_.clear();
    status_ = "Getting a code\xE2\x80\xA6";
    std::weak_ptr<SignInScreen> weak = shared_from_this();
    tasks::Run([weak] {
        auth::DeviceCode dc = auth::StartSignIn();
        tasks::Post([weak, dc] {
            auto self = weak.lock();
            if (!self)
                return;
            self->busy_ = false;
            if (!dc.error.empty())
            {
                self->error_ = dc.error;
                self->status_.clear();
                return;
            }
            std::string url = dc.verificationUrl;
            for (const char* prefix : {"https://", "http://", "www."})
                if (util::StartsWith(url, prefix))
                    url = url.substr(strlen(prefix));
            self->url_ = url;
            self->code_ = dc.userCode;
            self->deviceCode_ = dc.deviceCode;
            self->interval_ = dc.intervalSeconds;
            self->expiresAt_ = dc.expiresAt;
            self->nextPoll_ = util::NowMs() + dc.intervalSeconds * 1000;
            self->status_ = "Waiting for you to enter the code\xE2\x80\xA6";
        });
    });
}

bool SignInScreen::Update(int64_t nowMs)
{
    if (!started_)
    {
        started_ = true;
        RequestCode();
        return true;
    }
    if (busy_ || code_.empty())
        return false;
    if (util::UnixSeconds() > expiresAt_)
    {
        RequestCode(); // the code ran out; get a fresh one
        return true;
    }
    if (nowMs < nextPoll_)
        return false;
    busy_ = true;
    auth::DeviceCode dc;
    dc.deviceCode = deviceCode_;
    std::weak_ptr<SignInScreen> weak = shared_from_this();
    tasks::Run([weak, dc] {
        std::string error;
        auth::PollResult result = auth::PollSignIn(dc, error);
        std::string name = result == auth::PollResult::Done ? auth::AccountName() : "";
        tasks::Post([weak, result, error, name] {
            auto self = weak.lock();
            if (!self)
                return;
            self->busy_ = false;
            self->nextPoll_ = util::NowMs() + self->interval_ * 1000;
            switch (result)
            {
            case auth::PollResult::Pending:
                break;
            case auth::PollResult::SlowDown:
                self->interval_ += 3;
                self->nextPoll_ = util::NowMs() + self->interval_ * 1000;
                break;
            case auth::PollResult::Done:
                self->app_->Toast(name.empty() ? "Signed in" : "Signed in as " + name);
                self->app_->Pop();
                break;
            case auth::PollResult::Denied:
                self->code_.clear();
                self->error_ = "Sign-in was cancelled on the other device. Press \xC3\x97 to get a new code.";
                self->status_.clear();
                break;
            case auth::PollResult::Expired:
                self->RequestCode();
                break;
            case auth::PollResult::Error:
                Log("sign-in poll: %s", error.c_str());
                self->status_ = "Still waiting\xE2\x80\xA6 (" + error + ")";
                break;
            }
        });
    });
    return true;
}

void SignInScreen::OnButton(Button b)
{
    if (b == Button::Circle)
        app_->Pop();
    else if (b == Button::Cross && !busy_ && code_.empty())
        RequestCode();
}

void SignInScreen::Draw(Canvas& c)
{
    c.Clear(theme::Background);
    Font& font = app_->font();
    Font& bold = app_->bold();
    int left = 200;
    int width = c.width() - left * 2;
    bold.Draw(c, "Sign in to YouTube", left, 150, 52, theme::Text);
    int y = 220;
    for (const auto& line : font.Wrap("Signing in gets you your subscriptions and recommendations, and lets videos play when YouTube asks to confirm you're not a bot. You never type your password on the console.", 28, width, 3))
    {
        font.Draw(c, line, left, y, 28, theme::SubText);
        y += 40;
    }

    int boxY = 380;
    c.FillRoundRect(left, boxY, width, 460, 28, theme::Panel);
    if (!code_.empty())
    {
        font.Draw(c, "1.  On your phone or computer, go to", left + 70, boxY + 90, 32, theme::SubText);
        bold.Draw(c, url_, left + 130, boxY + 160, 56, theme::Accent);
        font.Draw(c, "2.  Sign in to your Google account and enter this code", left + 70, boxY + 250, 32, theme::SubText);
        int codeW = bold.Measure(code_, 72);
        c.FillRoundRect(left + 110, boxY + 280, codeW + 80, 120, 20, theme::PanelLight);
        bold.Draw(c, code_, left + 150, boxY + 368, 72, theme::Text);
    }
    else if (!error_.empty())
    {
        int ly = boxY + 120;
        for (const auto& line : font.Wrap(error_, 32, width - 140, 5))
        {
            font.Draw(c, line, left + 70, ly, 32, theme::Text);
            ly += 46;
        }
    }
    if (!status_.empty())
        font.Draw(c, status_, left, boxY + 540, 30, theme::SubText, width);

    std::vector<std::pair<std::string, std::string>> hints = {{App::kCircle, "Cancel"}};
    if (code_.empty() && !busy_)
        hints.insert(hints.begin(), {App::kCross, "Try again"});
    app_->DrawHints(c, c.width() - left, c.height() - 80, hints);
}
