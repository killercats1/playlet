#include "../core/auth.h"
#include "../core/library.h"
#include "../core/storage.h"
#include "remote.h"
#include "screens.h"
#include "update.h"

#include <algorithm>

namespace
{
library::Settings& S()
{
    return library::GetSettings();
}

const int kHeader = 160;
const int kRowH = 78;

const char* ModeText(sponsorblock::Mode m)
{
    switch (m)
    {
    case sponsorblock::Mode::Auto:
        return "Skip automatically";
    case sponsorblock::Mode::Ask:
        return "Ask me";
    default:
        return "Don't skip";
    }
}

sponsorblock::Mode NextMode(sponsorblock::Mode m, int dir)
{
    int i = (int)m + (dir < 0 ? 2 : 1);
    return (sponsorblock::Mode)(i % 3);
}
} // namespace

SettingsScreen::SettingsScreen(App* app) : Screen(app)
{
    items_.push_back({"YouTube account", "", nullptr, nullptr});
    items_.push_back({"", "Sign in (subscriptions, recommendations, fewer playback blocks)",
                      [] {
                          if (!auth::SignedIn())
                              return std::string("Not signed in \xE2\x80\x94 press \xC3\x97");
                          std::string name = auth::AccountName();
                          return name.empty() ? std::string("Signed in") : "Signed in as " + name;
                      },
                      [app](int dir) {
                          if (dir != 0)
                              return;
                          if (!auth::SignedIn())
                          {
                              app->Push(std::make_shared<SignInScreen>(app));
                              return;
                          }
                          app->ShowMenu("Sign out of YouTube on this console?", {{"Sign out", [app] {
                                                                                      auth::SignOut();
                                                                                      app->Toast("Signed out");
                                                                                  }},
                                                                                 {"Cancel", nullptr}});
                      }});

    items_.push_back({"Playback", "", nullptr, nullptr});
    items_.push_back({"", "Video quality",
                      [] {
                          return std::string(S().quality == 1080 ? "1080p HD (experimental)" : S().quality == 720 ? "720p HD (experimental)" : "360p (most reliable)");
                      },
                      [](int dir) {
                          const int order[] = {360, 720, 1080};
                          int i = S().quality == 1080 ? 2 : S().quality == 720 ? 1 : 0;
                          i = (i + (dir < 0 ? 2 : 1)) % 3;
                          S().quality = order[i];
                          library::SaveSettings();
                      }});
    items_.push_back({"", "Play the next video automatically",
                      [] { return std::string(S().autoplay ? "On" : "Off"); },
                      [](int) {
                          S().autoplay = !S().autoplay;
                          library::SaveSettings();
                      }});
    items_.push_back({"", "Speed new videos start at",
                      [] {
                          char buf[16];
                          snprintf(buf, sizeof(buf), "%.2gx", S().speedPercent / 100.0);
                          return std::string(buf);
                      },
                      [](int dir) {
                          const int speeds[] = {50, 75, 100, 125, 150, 175, 200};
                          int i = 2;
                          for (int k = 0; k < 7; k++)
                              if (speeds[k] == S().speedPercent)
                                  i = k;
                          i = std::max(0, std::min(6, i + (dir < 0 ? -1 : 1)));
                          S().speedPercent = speeds[i];
                          library::SaveSettings();
                      }});
    items_.push_back({"", "Captions",
                      [] {
                          if (!S().captions)
                              return std::string("Off");
                          std::string v = "On (" + S().captionLanguage;
                          if (!S().translateTo.empty())
                              v += " \xE2\x86\x92 " + S().translateTo;
                          return v + ")";
                      },
                      [](int) {
                          S().captions = !S().captions;
                          library::SaveSettings();
                      }});
    items_.push_back({"", "Caption size",
                      [] { return std::string(S().captionSize == 0 ? "Small" : S().captionSize == 2 ? "Large" : "Medium"); },
                      [](int dir) {
                          S().captionSize = (S().captionSize + (dir < 0 ? 2 : 1)) % 3;
                          library::SaveSettings();
                      }});
    items_.push_back({"", "Show like / dislike counts (Return YouTube Dislike)",
                      [] { return std::string(S().showDislikes ? "On" : "Off"); },
                      [](int) {
                          S().showDislikes = !S().showDislikes;
                          library::SaveSettings();
                      }});

    items_.push_back({"", "Community titles instead of clickbait (DeArrow)",
                      [] { return std::string(S().dearrow ? "On" : "Off"); },
                      [](int) {
                          S().dearrow = !S().dearrow;
                          library::SaveSettings();
                      }});

    items_.push_back({"Phone remote", "", nullptr, nullptr});
    items_.push_back({"", "Control Playlet from your phone (press \xC3\x97 for the QR code)",
                      [] {
                          if (!S().phoneRemote)
                              return std::string("Off");
                          return std::string(remote::Running() ? "On" : "Starting");
                      },
                      [app](int dir) {
                          if (dir == 0)
                          {
                              S().phoneRemote = true;
                              library::SaveSettings();
                              app->OpenPhoneRemote();
                              return;
                          }
                          S().phoneRemote = !S().phoneRemote;
                          library::SaveSettings();
                          if (S().phoneRemote)
                              remote::Start(app);
                          else
                              app->Toast("Phone remote off");
                      }});

    items_.push_back({"SponsorBlock \xE2\x80\x94 skip sponsors and more (community data from sponsor.ajay.app)", "", nullptr, nullptr});
    for (const auto& cat : sponsorblock::Categories())
    {
        std::string id = cat.id;
        items_.push_back({"", cat.label,
                          [id] { return std::string(ModeText(S().sponsorModes[id])); },
                          [id](int dir) {
                              S().sponsorModes[id] = NextMode(S().sponsorModes[id], dir);
                              library::SaveSettings();
                          }});
    }

    items_.push_back({"Your data", "", nullptr, nullptr});
    items_.push_back({"", "Clear watch history",
                      [] { return std::to_string(library::History().size()) + " videos"; },
                      [app](int dir) {
                          if (dir != 0)
                              return;
                          app->ShowMenu("Clear your watch history?", {{"Yes, clear it", [app] {
                                                                            library::ClearHistory();
                                                                            app->Toast("Watch history cleared");
                                                                        }},
                                                                       {"Cancel", nullptr}});
                      }});

    items_.push_back({"About", "", nullptr, nullptr});
    items_.push_back({"", "Playlet for PS4 (press \xC3\x97 to check for updates)", [] { return std::string("version " PLAYLET_PS4_VERSION); },
                      [app](int dir) {
                          if (dir == 0)
                              update::Check(app, true);
                      }});
    items_.push_back({"", "Log file (send this if something breaks)", [] { return storage::PathFor("log.txt"); }, nullptr});

    focus_ = 1;
}

void SettingsScreen::OnButton(Button b)
{
    auto move = [this](int dir) {
        int i = focus_;
        while (true)
        {
            i += dir;
            if (i < 0 || i >= (int)items_.size())
                return;
            if (items_[i].section.empty())
            {
                focus_ = i;
                return;
            }
        }
    };
    Item& item = items_[focus_];
    switch (b)
    {
    case Button::Up:
        move(-1);
        break;
    case Button::Down:
        move(1);
        break;
    case Button::Left:
        if (item.change)
            item.change(-1);
        break;
    case Button::Right:
        if (item.change)
            item.change(1);
        break;
    case Button::Cross:
        if (item.change)
            item.change(0);
        break;
    case Button::Circle:
    case Button::Options:
        app_->Pop();
        break;
    default:
        break;
    }
    // keep the focused row on screen
    int y = focus_ * kRowH;
    int visible = app_->height() - kHeader - 80;
    if (y - scrollY_ > visible - kRowH * 2)
        scrollY_ = (float)(y - visible + kRowH * 2);
    if (y - scrollY_ < kRowH)
        scrollY_ = (float)std::max(0, y - kRowH);
}

void SettingsScreen::Draw(Canvas& c)
{
    c.Clear(theme::Background);
    Font& font = app_->font();
    Font& bold = app_->bold();
    int left = 160, width = c.width() - 320;
    c.SetClip({0, kHeader - 20, c.width(), c.height() - kHeader + 20});
    for (size_t i = 0; i < items_.size(); i++)
    {
        const Item& item = items_[i];
        int y = kHeader + (int)i * kRowH - (int)scrollY_;
        if (y + kRowH < 0 || y > c.height())
            continue;
        if (!item.section.empty())
        {
            bold.Draw(c, item.section, left, y + 56, 26, theme::Accent, width);
            continue;
        }
        bool focused = (int)i == focus_;
        if (focused)
            c.FillRoundRect(left - 24, y + 6, width + 48, kRowH - 10, 16, theme::PanelLight);
        std::string value = item.value ? item.value() : "";
        int valueW = 0;
        if (!value.empty())
        {
            std::string shown = (focused && item.change) ? "\xE2\x97\x80  " + value + "  \xE2\x96\xB6" : value;
            valueW = font.Measure(shown, 26);
            font.Draw(c, shown, left + width - valueW, y + 52, 26, focused ? theme::Text : theme::SubText);
        }
        font.Draw(c, item.label, left, y + 52, 28, theme::Text, width - valueW - 40);
    }
    c.ResetClip();
    c.FillRect(0, 0, c.width(), kHeader - 20, theme::Background);
    bold.Draw(c, "Settings", left, 90, 44, theme::Text);
    app_->DrawHints(c, c.width() - left, 88, {{"\xE2\x97\x80\xE2\x96\xB6", "Change"}, {App::kCircle, "Back"}});
}
