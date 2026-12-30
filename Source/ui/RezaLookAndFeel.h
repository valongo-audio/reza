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
        setColour (juce::PopupMenu::backgroundColourId, Palette::bgRack);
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

    void drawPopupMenuBackground (juce::Graphics& g, int width, int height) override
    {
        const auto bounds = juce::Rectangle<float> (0.0f, 0.0f, static_cast<float> (width), static_cast<float> (height));
        g.setColour (Palette::bgRack);
        g.fillRoundedRectangle (bounds, 6.0f);
        g.setColour (Palette::borderBright);
        g.drawRoundedRectangle (bounds.reduced (0.5f), 6.0f, 1.0f);
    }

    juce::Font getPopupMenuFont() override
    {
        return juce::Font (juce::FontOptions (12.5f));
    }
};

} // namespace reza::ui
