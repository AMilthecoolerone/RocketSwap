#include "ui/pages/DonationsPage.h"

#include <windows.h>
#include <shellapi.h>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <nlohmann/json.hpp>

#include "ui/components/Button.h"
#include "ui/components/PageHeader.h"
#include "ui/components/Panel.h"
#include "ui/components/Toast.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/core/ScrollArea.h"
#include "ui/core/Widget.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"

namespace rs::ui {
void DonationsPage::Draw(const ImRect& content, PageContext& context) {
    if (!animationsLoaded_) {
        animationsLoaded_ = true;
        try {
            std::ifstream file(context.assetsDir + "/images/supporter-roles/animations.json");
            const auto data = nlohmann::json::parse(file);
            for (size_t i = 0; i < animations_.size() && i < data.size(); ++i) {
                auto& animation = animations_[i];
                animation.file = data[i].at("file").get<std::string>();
                animation.columns = std::max(1, data[i].at("columns").get<int>());
                animation.cell = std::max(1, data[i].at("cell").get<int>());
                animation.ends = data[i].at("ends").get<std::vector<int>>();
                if (!std::is_sorted(animation.ends.begin(), animation.ends.end()) ||
                    (!animation.ends.empty() && animation.ends.front() <= 0)) animation.ends.clear();
            }
        } catch (...) { /* Role names remain available if optional artwork is missing. */ }
    }
    const auto& c = theme::C();
    const auto& m = theme::M();
    const float scale = theme::Active().scale();
    ImGui::SetCursorScreenPos(content.Min);
    if (!BeginScrollArea("##donationsScroll", content.GetSize())) {
        EndScrollArea();
        return;
    }
    ImRect area = PageColumn(content.GetWidth(), 1040.0f * scale);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    PageHeader(TakeTop(area, PageHeaderHeight(nullptr, area.GetWidth())), "Donate", nullptr);
    SkipTop(area, m.x4l);

    const bool stacked = area.GetWidth() < 860.0f * scale;
    const float gap = m.x5l;
    const float panelWidth = stacked ? area.GetWidth() : 392.0f * scale;
    const float storyWidth = stacked ? area.GetWidth() : area.GetWidth() - panelWidth - gap;
    const float readingWidth = std::min(storyWidth, 480.0f * scale);
    const char* intro = "Rocket Swap is 100% free. Donations are optional, and every contribution helps keep it available for everyone.";
    const char* funding = "Your support helps us with more updates, development, and hosting.";
    const char* thanks = "Thank you for supporting Rocket Swap.";
    const float introHeight = draw::TextWrappedHeight(type::Role::ReadingBody, readingWidth, intro);
    const float fundingHeight = draw::TextWrappedHeight(type::Role::ReadingBody, readingWidth, funding);
    const float thanksHeight = draw::TextWrappedHeight(type::Role::ReadingBody, readingWidth, thanks);
    const float headlineHeight = type::LineHeight(type::Role::NumericLarge);
    const float eyebrowHeight = type::LineHeight(type::Role::Caption);
    const float storyHeight = headlineHeight * 2 + m.lg + introHeight +
                             m.x4l + type::LineHeight(type::Role::SectionTitle) + m.md +
                             fundingHeight + m.x4l + thanksHeight;
    ButtonOptions donate;
    donate.variant = ButtonVariant::Primary;
    donate.trailingIcon = icons::Icon::ExternalLink;
    const char* label = "Donate on our website";
    const float buttonHeight = ButtonHeight(donate.size);
    const float panelTitleHeight = type::LineHeight(type::Role::Display);
    const char* roleIntro = "A Discord role to thank you for your support.";
    const float innerWidth = panelWidth - m.x3l * 2;
    const float roleIntroHeight = draw::TextWrappedHeight(type::Role::Body, innerWidth, roleIntro);
    const float tierHeight = 72.0f * scale;
    const float panelHeight = m.x3l * 2 + panelTitleHeight + m.sm + roleIntroHeight + m.x3l +
                             tierHeight * 3 + m.x3l + buttonHeight + m.md + eyebrowHeight;
    ImRect row = TakeTop(area, stacked ? storyHeight + gap + panelHeight : std::max(storyHeight, panelHeight));
    ImRect story(row.Min.x, row.Min.y, row.Min.x + storyWidth, row.Min.y + storyHeight);
    ImRect panel = stacked
        ? ImRect(row.Min.x, story.Max.y + gap, row.Max.x, story.Max.y + gap + panelHeight)
        : ImRect(row.Max.x - panelWidth, row.Min.y, row.Max.x, row.Min.y + panelHeight);

    draw::TextIn(dl, type::Role::NumericLarge, TakeTop(story, headlineHeight), c.textPrimary,
                 "Keep Rocket Swap", draw::Align::Left);
    draw::TextIn(dl, type::Role::NumericLarge, TakeTop(story, headlineHeight), c.accent,
                 "free for everyone.", draw::Align::Left);
    SkipTop(story, m.lg);
    draw::TextWrapped(dl, type::Role::ReadingBody, TakeTop(story, introHeight).Min, readingWidth, c.textSecondary, intro);
    SkipTop(story, m.x4l);
    draw::TextIn(dl, type::Role::SectionTitle, TakeTop(story, type::LineHeight(type::Role::SectionTitle)),
                 c.textPrimary, "Where your support goes", draw::Align::Left);
    SkipTop(story, m.md);
    draw::TextWrapped(dl, type::Role::ReadingBody, TakeTop(story, fundingHeight).Min, readingWidth, c.textSecondary, funding);
    SkipTop(story, m.x4l);
    draw::TextWrapped(dl, type::Role::ReadingBody, TakeTop(story, thanksHeight).Min, readingWidth, c.textSecondary, thanks);

    draw::Shadow(dl, panel, m.radiusXl, 14.0f * scale, 0.35f);
    Surface(panel, SurfaceLevel::Raised, m.radiusXl);
    draw::RectOutline(dl, panel, c.accentBorder, m.radiusXl);
    ImRect inner = Inset(panel, m.x3l);
    draw::TextIn(dl, type::Role::Display, TakeTop(inner, panelTitleHeight), c.textPrimary,
                 "Supporter roles", draw::Align::Left);
    SkipTop(inner, m.sm);
    draw::TextWrapped(dl, type::Role::Body, TakeTop(inner, roleIntroHeight).Min, innerWidth, c.textSecondary, roleIntro);
    SkipTop(inner, m.x3l);
    struct Tier { const char* name; const char* amount; const char* detail; icons::Icon icon; ImU32 tint; };
    const Tier tiers[] = {
        {"Supporter", "Any amount", "", icons::Icon::Heart, c.accent},
        {"Elite Supporter", "$25", "or more", icons::Icon::Star, c.info},
        {"VIP Supporter", "$50", "or more", icons::Icon::Trophy, c.warning}
    };
    for (int i = 0; i < 3; ++i) {
        ImRect tier = TakeTop(inner, tierHeight);
        if (i > 0) draw::HDivider(dl, tier.Min.x, tier.Max.x, tier.Min.y, c.borderSubtle);
        const ImRect iconBox(tier.Min.x, tier.GetCenter().y - 18.0f * scale,
                             tier.Min.x + 36.0f * scale, tier.GetCenter().y + 18.0f * scale);
        const auto& animation = animations_[i];
        if (!animation.ends.empty()) {
            const auto texture = context.Image("images/supporter-roles/" + animation.file);
            if (texture.valid()) {
                const int time = static_cast<int>(std::fmod(ImGui::GetTime() * 1000.0, animation.ends.back()));
                const int frame = static_cast<int>(std::upper_bound(animation.ends.begin(), animation.ends.end(), time) - animation.ends.begin());
                const float x = static_cast<float>((frame % animation.columns) * animation.cell);
                const float y = static_cast<float>((frame / animation.columns) * animation.cell);
                const ImVec2 uv0((x + 0.5f) / texture.size.x, (y + 0.5f) / texture.size.y);
                const ImVec2 uv1((x + animation.cell - 0.5f) / texture.size.x, (y + animation.cell - 0.5f) / texture.size.y);
                dl->AddImage(texture.id, iconBox.Min, iconBox.Max, uv0, uv1);
            }
        }
        ImRect name(tier.Min.x + 48.0f * scale, tier.Min.y, tier.Max.x - 100.0f * scale, tier.Max.y);
        draw::TextIn(dl, type::Role::BodyStrong, name, c.textPrimary, tiers[i].name, draw::Align::Left);
        ImRect amount(tier.Max.x - 100.0f * scale, tier.Min.y, tier.Max.x, tier.Max.y);
        if (i == 0) {
            draw::TextIn(dl, type::Role::BodyStrong, amount, tiers[i].tint, tiers[i].amount, draw::Align::Right);
        } else {
            const float valueHeight = type::LineHeight(type::Role::Numeric);
            const float detailHeight = type::LineHeight(type::Role::Caption);
            const float y = amount.GetCenter().y - (valueHeight + detailHeight) * 0.5f;
            draw::TextIn(dl, type::Role::Numeric, ImRect(amount.Min.x, y, amount.Max.x, y + valueHeight),
                         c.textPrimary, tiers[i].amount, draw::Align::Right);
            draw::TextIn(dl, type::Role::Caption,
                         ImRect(amount.Min.x, y + valueHeight, amount.Max.x, y + valueHeight + detailHeight),
                         c.textTertiary, tiers[i].detail, draw::Align::Right);
        }
    }
    SkipTop(inner, m.x3l);
    if (Button("##donateWebsite", TakeTop(inner, buttonHeight), label, donate)) {
        const auto result = reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open",
            L"https://rocketswap.dev/donate", nullptr, nullptr, SW_SHOWNORMAL));
        if (result <= 32) PushToast(ToastTone::Error, "Could not open website", "Visit rocketswap.dev/donate in your browser.");
    }
    SkipTop(inner, m.md);
    draw::TextIn(dl, type::Role::Caption, TakeTop(inner, eyebrowHeight), c.textTertiary,
                 "Opens rocketswap.dev/donate", draw::Align::Center);
    SkipTop(area, PageBottomPadding());
    ReserveTo(area.Min.y);
    EndScrollArea();
}
}  // namespace rs::ui
