#include "../ui/qr.h"
#include "remote.h"
#include "screens.h"

RemoteScreen::RemoteScreen(App* app) : Screen(app)
{
    url_ = remote::Url();
}

bool RemoteScreen::Update(int64_t nowMs)
{
    std::string url = remote::Url();
    if (url != url_)
    {
        url_ = url;
        return true;
    }
    return false;
}

void RemoteScreen::OnButton(Button b)
{
    if (b == Button::Circle || b == Button::Cross || b == Button::TouchPad)
        app_->Pop();
}

void RemoteScreen::Draw(Canvas& c)
{
    c.Clear(theme::Background);
    Font& font = app_->font();
    Font& bold = app_->bold();
    int left = 160;
    bold.Draw(c, "Phone remote", left, 150, 48, theme::Text);
    if (url_.empty())
    {
        std::string why = remote::Error();
        font.Draw(c, why.empty() ? "Starting\xE2\x80\xA6" : why, left, 240, 30, theme::SubText, c.width() - 2 * left);
        app_->DrawHints(c, c.width() - left, c.height() - 80, {{App::kCircle, "Back"}});
        return;
    }
    static std::string lastUrl;
    static qr::Code code;
    if (lastUrl != url_)
    {
        lastUrl = url_;
        code = qr::Make(url_);
    }
    int box = 560;
    int qx = c.width() - left - box, qy = 200;
    qr::Draw(c, code, qx, qy, box);

    const char* steps[] = {
        "1.  Connect your phone to the same Wi-Fi as this console.",
        "2.  Scan the code with the phone's camera.",
        "3.  Search, play or queue videos, paste a YouTube link, or use",
        "     the buttons on the page like this controller.",
    };
    int y = 280;
    for (const char* s : steps)
    {
        font.Draw(c, s, left, y, 30, theme::Text, qx - left - 60);
        y += 56;
    }
    font.Draw(c, "Or type this address in the phone's browser:", left, y + 40, 26, theme::SubText);
    bold.Draw(c, url_, left, y + 90, 28, theme::Accent, qx - left - 40);
    font.Draw(c, "The address has a key in it, so only people who can see this screen can use it.", left, y + 160, 24, theme::SubText, qx - left - 40);
    font.Draw(c, "Turn it off in Settings if you don't use it.", left, y + 196, 24, theme::SubText, qx - left - 40);
    app_->DrawHints(c, c.width() - left, c.height() - 80, {{App::kCircle, "Back"}});
}
