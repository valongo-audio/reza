#pragma once

#include <JuceHeader.h>
#include "RezaTheme.h"

namespace reza::ui
{

/** Neo-Analog Rack LookAndFeel (Maqueta B). */
class RezaLookAndFeel final : public juce::LookAndFeel_V4
{
public:
    RezaLookAndFeel()
    {
        setColour (juce::ResizableWindow::backgroundColourId, Palette::bgDeep);
        setColour (juce::Label::textColourId, Palette::textPrimary);
        setColour (juce::TextButton::buttonColourId, Palette::bgControl);
        setColour (juce::TextButton::buttonOnColourId, Palette::accentCoral);
        setColour (juce::TextButton::textColourOffId, Palette::textPrimary);
        setColour (juce::TextButton::textColourOnId, Palette::bgDeep);
        setColour (juce::ComboBox::backgroundColourId, Palette::bgControl);
        setColour (juce::ComboBox::textColourId, Palette::textPrimary);
        setColour (juce::ComboBox::outlineColourId, Palette::borderSubtle);
        setColour (juce::ComboBox::arrowColourId, Palette::textSecondary);
        // Not quite opaque, so that the menu window lets the rounded corners show what is behind them.
        setColour (juce::PopupMenu::backgroundColourId, Palette::bgRack.withAlpha (0.995f));
        setColour (juce::PopupMenu::textColourId, Palette::textPrimary);
        setColour (juce::PopupMenu::highlightedBackgroundColourId, Palette::accentCoral);
        setColour (juce::PopupMenu::highlightedTextColourId, Palette::bgDeep);
        setColour (juce::PopupMenu::headerTextColourId, Palette::textMuted);
        setColour (juce::ScrollBar::thumbColourId, Palette::borderBright);
        setColour (juce::ScrollBar::trackColourId, Palette::bgDeep);
    }

    void drawComboBox (juce::Graphics& g,
                       int width,
                       int height,
                       bool isButtonDown,
                       int /*buttonX*/,
                       int /*buttonY*/,
                       int /*buttonW*/,
                       int /*buttonH*/,
                       juce::ComboBox& box) override
    {
        const auto bounds = juce::Rectangle<float> (0.0f, 0.0f, static_cast<float> (width), static_cast<float> (height)).reduced (0.5f);
        const float radius = 6.0f;

        g.setColour (isButtonDown ? Palette::bgModuleHover : Palette::bgControl);
        g.fillRoundedRectangle (bounds, radius);

        g.setColour (box.isEnabled() ? Palette::borderBright : Palette::borderSubtle);
        g.drawRoundedRectangle (bounds, radius, 1.0f);

        // Draw crisp chevron
        const float arrowX = static_cast<float> (width) - 16.0f;
        const float arrowY = static_cast<float> (height) * 0.5f;
        juce::Path chevron;
        chevron.startNewSubPath (arrowX - 3.5f, arrowY - 1.8f);
        chevron.lineTo (arrowX, arrowY + 2.2f);
        chevron.lineTo (arrowX + 3.5f, arrowY - 1.8f);

        g.setColour (box.isEnabled() ? Palette::textSecondary : Palette::textMuted);
        g.strokePath (chevron, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    juce::Font getComboBoxFont (juce::ComboBox&) override
    {
        return juce::Font (juce::FontOptions (11.8f, juce::Font::bold));
    }

    void positionComboBoxText (juce::ComboBox& box, juce::Label& label) override
    {
        label.setBounds (8, 1, box.getWidth() - 26, box.getHeight() - 2);
        label.setFont (getComboBoxFont (box));
    }

    void drawButtonBackground (juce::Graphics& g,
                               juce::Button& button,
                               const juce::Colour& /*backgroundColour*/,
                               bool shouldDrawButtonAsHighlighted,
                               bool shouldDrawButtonAsDown) override
    {
        const auto bounds = button.getLocalBounds().toFloat().reduced (0.5f);
        const float radius = 6.0f;
        const bool isOn = button.getToggleState();

        const bool bare = static_cast<bool> (button.getProperties().getWithDefault ("bare", false));
        if (bare && ! (shouldDrawButtonAsHighlighted || shouldDrawButtonAsDown))
            return; // only the icon until the pointer is over it

        juce::Colour fill = isOn
            ? button.findColour (juce::TextButton::buttonOnColourId)
            : button.findColour (juce::TextButton::buttonColourId);

        if (shouldDrawButtonAsDown)
            fill = fill.brighter (0.12f);
        else if (shouldDrawButtonAsHighlighted)
            fill = fill.brighter (0.06f);

        g.setColour (fill);
        g.fillRoundedRectangle (bounds, radius);

        const bool isSegmentOff = (! isOn) && static_cast<bool> (button.getProperties().getWithDefault ("segmentPill", false));
        if (! isSegmentOff && ! bare)
        {
            g.setColour (isOn ? fill.brighter (0.25f) : Palette::borderBright);
            g.drawRoundedRectangle (bounds, radius, 1.0f);
        }
    }

    juce::Font getTextButtonFont (juce::TextButton&, int buttonHeight) override
    {
        return juce::Font (juce::FontOptions (std::min (12.5f, static_cast<float> (buttonHeight) * 0.56f), juce::Font::bold));
    }

    // --- popup menus: one drawing for every PopupMenu and ComboBox list (W5.4 step 6) -----------------------------------------------

    /** The snapshot tool opens menus inside the editor to draw them; a plug-in leaves it null and they open as windows. */
    juce::Component* menuHost = nullptr;

    juce::Component* getParentComponentForMenuOptions (const juce::PopupMenu::Options& options) override
    {
        return menuHost != nullptr ? menuHost : options.getParentComponent();
    }

    juce::Font getPopupMenuFont() override
    {
        return juce::Font (juce::FontOptions (12.5f));
    }

    int getPopupMenuBorderSize() override { return 6; }

    void drawPopupMenuBackground (juce::Graphics& g, int width, int height) override
    {
        const auto box = juce::Rectangle<int> (width, height).toFloat();
        g.setColour (findColour (juce::PopupMenu::backgroundColourId));
        g.fillRoundedRectangle (box, 8.0f);
        g.setColour (Palette::borderBright);
        g.drawRoundedRectangle (box.reduced (0.5f), 8.0f, 1.0f);
    }

    void getIdealPopupMenuItemSize (const juce::String& text, bool isSeparator, int standardHeight, int& width, int& height) override
    {
        if (isSeparator)
        {
            width = 40;
            height = 9;
            return;
        }
        // 10 each side and 28 for the tick or the submenu arrow.
        width = juce::GlyphArrangement::getStringWidthInt (getPopupMenuFont(), text) + 48;
        height = standardHeight > 0 ? juce::jlimit (22, 32, standardHeight) : 25;
    }

    void getIdealPopupMenuSectionHeaderSizeWithOptions (const juce::String& text, int, int& width, int& height,
                                                        const juce::PopupMenu::Options&) override
    {
        width = juce::GlyphArrangement::getStringWidthInt (menuHeaderFont(), text) + 24;
        height = 23;
    }

    void drawPopupMenuSectionHeader (juce::Graphics& g, const juce::Rectangle<int>& area, const juce::String& name) override
    {
        g.setColour (Palette::textMuted);
        g.setFont (menuHeaderFont());
        g.drawText (name, area.reduced (10, 0), juce::Justification::centredLeft, true);
    }

    void drawPopupMenuItem (juce::Graphics& g, const juce::Rectangle<int>& area, bool isSeparator, bool isActive, bool isHighlighted,
                            bool isTicked, bool hasSubMenu, const juce::String& text, const juce::String& shortcut,
                            const juce::Drawable* icon, const juce::Colour* textColour) override
    {
        if (isSeparator)
        {
            g.setColour (Palette::borderSubtle);
            g.fillRect (area.getX() + 6, area.getCentreY(), area.getWidth() - 12, 1);
            return;
        }

        const auto row = area.reduced (0, 1);
        const bool lit = isHighlighted && isActive;
        if (lit || isTicked)
        {
            g.setColour (lit ? Palette::accentCoral : Palette::borderSubtle);
            g.fillRoundedRectangle (row.toFloat(), 4.0f);
        }

        const float alpha = isActive ? 1.0f : 0.38f;
        const auto ink = (lit ? Palette::bgDeep : textColour != nullptr ? *textColour : Palette::textPrimary).withMultipliedAlpha (alpha);
        auto r = row.reduced (10, 0);

        if (hasSubMenu)
        {
            const auto a = r.removeFromRight (8).toFloat();
            juce::Path arrow;
            arrow.addTriangle (a.getX() + 1.0f, a.getCentreY() - 4.0f, a.getX() + 1.0f, a.getCentreY() + 4.0f, a.getRight() - 1.0f, a.getCentreY());
            g.setColour (ink);
            g.fillPath (arrow);
        }
        if (isTicked)
        {
            const auto t = r.removeFromRight (18).toFloat();
            juce::Path tick;
            tick.startNewSubPath (t.getX() + 3.0f, t.getCentreY());
            tick.lineTo (t.getX() + 7.0f, t.getCentreY() + 4.0f);
            tick.lineTo (t.getX() + 14.0f, t.getCentreY() - 4.0f);
            g.setColour ((lit ? Palette::bgDeep : Palette::accentCoral).withMultipliedAlpha (alpha));
            g.strokePath (tick, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        if (shortcut.isNotEmpty())
        {
            const juce::Font small (juce::FontOptions (11.0f));
            g.setColour ((lit ? Palette::bgDeep : Palette::textMuted).withMultipliedAlpha (alpha));
            g.setFont (small);
            g.drawText (shortcut, r.removeFromRight (juce::GlyphArrangement::getStringWidthInt (small, shortcut) + 6),
                        juce::Justification::centredRight, false);
            r.removeFromRight (8);
        }
        if (icon != nullptr)
        {
            icon->drawWithin (g, r.removeFromLeft (18).toFloat().reduced (1.0f), juce::RectanglePlacement::centred, alpha);
            r.removeFromLeft (6);
        }

        g.setColour (ink);
        g.setFont (getPopupMenuFont());
        g.drawText (text, r, juce::Justification::centredLeft, true);
    }

private:
    static juce::Font menuHeaderFont() { return juce::Font (juce::FontOptions (10.5f, juce::Font::bold)); }
};

namespace menus
{
/** Opens `menu` in the style of the editor `owner` is in (submenus take it from their menu). The only way a menu is opened: JUCE gives a menu
    built in code its own look, whatever component it opens from (cmake/CheckMenus.cmake holds the rule). */
template <typename... Callback>
void show (juce::PopupMenu menu, juce::Component& owner, const juce::PopupMenu::Options& options, Callback&&... callback)
{
    menu.setLookAndFeel (&owner.getLookAndFeel());

    // A menu gets its keys through the plug-in's view. Reza's editor does not hold the focus after a click, so the view takes it.
    if (juce::Component::getCurrentlyFocusedComponent() == nullptr)
        if (auto* peer = owner.getPeer())
            peer->grabFocus();

    menu.showMenuAsync (options, std::forward<Callback> (callback)...);
}
} // namespace menus

} // namespace reza::ui
