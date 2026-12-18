#pragma once

#include <JuceHeader.h>
#include "../RezaParams.h"
#include "../RezaSessionTools.h"
#include "RezaTheme.h"
#include "../dsp/CcMap.h"
#include "../dsp/LastCc.h"

#include <array>
#include <cmath>
#include <functional>
#include <vector>

namespace reza::ui
{

/** Modal overlay for MIDI channel, UI scale, per-voice MIDI note map, choke groups and, on its second page, the CC map. */
class SettingsOverlay final : public juce::Component
{
public:
    SettingsOverlay (reza::ParamBank& bank,
                     std::function<void()> onCloseCallback,
                     std::function<void (float)> onUiScaleCallback = {},
                     std::function<void (const std::string&)> onBeginUndoCallback = {},
                     std::function<void()> onCommitUndoCallback = {})
        : paramBank (bank),
          onClose (std::move (onCloseCallback)),
          onUiScale (std::move (onUiScaleCallback)),
          onBeginUndo (std::move (onBeginUndoCallback)),
          onCommitUndo (std::move (onCommitUndoCallback))
    {
        channelBox.addItem ("All (Omni)", 1);
        for (int ch = 1; ch <= 16; ++ch)
            channelBox.addItem ("Channel " + juce::String (ch), ch + 1);
        channelBox.onChange = [this]
        {
            const int id = channelBox.getSelectedId();
            if (id >= 1)
            {
                if (onBeginUndo) onBeginUndo ("MIDI Channel");
                paramBank.setMidiChannel (id - 1);
                if (onCommitUndo) onCommitUndo();
            }
        };
        addAndMakeVisible (channelBox);

        for (std::size_t i = 0; i < kAllowedUiScales.size(); ++i)
        {
            const float s = kAllowedUiScales[i];
            auto& btn = scaleBtns[i];
            btn.setButtonText (juce::String (uiScalePercent (s)) + "%");
            btn.setTooltip ("Set UI Scale to " + juce::String (uiScalePercent (s)) + "% (saved across sessions)");
            btn.setClickingTogglesState (false);
            btn.setColour (juce::TextButton::buttonColourId, Palette::bgWell);
            btn.setColour (juce::TextButton::buttonOnColourId, Palette::accentCoral);
            btn.setColour (juce::TextButton::textColourOffId, Palette::textSecondary);
            btn.setColour (juce::TextButton::textColourOnId, Palette::bgDeep);
            btn.onClick = [this, s]
            {
                setCurrentUiScale (s);
                if (onUiScale)
                    onUiScale (s);
            };
            addAndMakeVisible (btn);
        }

        for (int v = 0; v < kNumVoices; ++v)
        {
            const auto vu = static_cast<std::size_t> (v);
            auto& noteBox = noteBoxes[vu];
            for (int n = 0; n < 128; ++n)
                noteBox.addItem (juce::String (n) + juce::String::fromUTF8 (" · ") + midiNoteToName (n), n + 1);
            noteBox.onChange = [this, v]
            {
                const int id = noteBoxes[static_cast<std::size_t> (v)].getSelectedId();
                if (id >= 1)
                {
                    if (onBeginUndo) onBeginUndo ("MIDI Note");
                    paramBank.setMidiNote (v, id - 1);
                    if (onCommitUndo) onCommitUndo();
                }
            };
            addAndMakeVisible (noteBox);

            auto& chokeBox = chokeBoxes[vu];
            chokeBox.addItem ("Off", 1);
            for (int g = 1; g <= kMaxChokeGroup; ++g)
                chokeBox.addItem ("Group " + juce::String (g), g + 1);
            chokeBox.onChange = [this, v]
            {
                const int id = chokeBoxes[static_cast<std::size_t> (v)].getSelectedId();
                if (id >= 1)
                {
                    if (onBeginUndo) onBeginUndo ("Choke Group");
                    paramBank.setChokeGroup (v, id - 1);
                    if (onCommitUndo) onCommitUndo();
                }
            };
            addAndMakeVisible (chokeBox);
        }

        resetBtn.setButtonText ("Reset GM Defaults");
        resetBtn.onClick = [this]
        {
            if (onBeginUndo) onBeginUndo ("Reset GM Defaults");
            paramBank.setMidiChannel (0);
            for (int v = 0; v < kNumVoices; ++v)
            {
                const auto& info = kVoiceInfo[static_cast<std::size_t> (v)];
                paramBank.setMidiNote (v, info.defaultNote);
                paramBank.setChokeGroup (v, info.defaultChoke);
            }
            if (onCommitUndo) onCommitUndo();
            refreshFromBank();
        };
        addAndMakeVisible (resetBtn);

        doneBtn.setButtonText ("Done");
        doneBtn.setColour (juce::TextButton::buttonColourId, Palette::accentCoral);
        doneBtn.setColour (juce::TextButton::textColourOffId, Palette::bgDeep);
        doneBtn.onClick = [this]
        {
            if (onClose)
                onClose();
        };
        addAndMakeVisible (doneBtn);

        // ---- Page tabs: KIT & MIDI | MIDI CC ----
        const char* tabNames[2] = { "KIT & MIDI", "MIDI CC" };
        for (int i = 0; i < 2; ++i)
        {
            auto& t = pageTabs[static_cast<std::size_t> (i)];
            t.setButtonText (tabNames[i]);
            t.setRadioGroupId (7101);
            t.setClickingTogglesState (true);
            t.setColour (juce::TextButton::buttonColourId, Palette::bgWell);
            t.setColour (juce::TextButton::buttonOnColourId, Palette::accentCoral);
            t.setColour (juce::TextButton::textColourOffId, Palette::textSecondary);
            t.setColour (juce::TextButton::textColourOnId, Palette::bgDeep);
            t.onClick = [this, i] { showCcPage (i == 1); };
            addAndMakeVisible (t);
        }
        pageTabs[0].setToggleState (true, juce::dontSendNotification);

        tradoLinkBtn.setButtonText ("Trado Link");
        tradoLinkBtn.setTooltip ("Replace the whole CC map with the four Trado lanes (selected voice)");
        tradoLinkBtn.setColour (juce::TextButton::buttonColourId, Palette::accentCoral);
        tradoLinkBtn.setColour (juce::TextButton::textColourOffId, Palette::bgDeep);
        tradoLinkBtn.onClick = [this]
        {
            if (ccHooks.onTradoLink)
                ccHooks.onTradoLink();
            refreshCc();
        };
        addChildComponent (tradoLinkBtn);

        clearAllBtn.setButtonText ("Clear all");
        clearAllBtn.setTooltip ("Remove every CC assignment");
        clearAllBtn.onClick = [this]
        {
            if (ccHooks.onClearAll)
                ccHooks.onClearAll();
            refreshCc();
        };
        addChildComponent (clearAllBtn);

        ccTable.onRemove = [this] (int cc)
        {
            if (ccHooks.onRemove)
                ccHooks.onRemove (cc);
            refreshCc();
        };
        ccViewport.setViewedComponent (&ccTable, false);
        ccViewport.setScrollBarsShown (true, false);
        ccViewport.setScrollBarThickness (8);
        addChildComponent (ccViewport);

        setCurrentUiScale (1.00f);
        refreshFromBank();
    }

    /** What the MIDI CC page reads and does. All callbacks run on the message thread. */
    struct CcHooks
    {
        const reza::dsp::CcMap* map = nullptr;
        std::function<reza::dsp::LastCcSnapshot()> lastCc;
        std::function<void()> onTradoLink;
        std::function<void()> onClearAll;
        std::function<void (int)> onRemove; // CC number
    };

    void setCcHooks (CcHooks hooks)
    {
        ccHooks = std::move (hooks);
        refreshCc();
    }

    /** Page 1 (MIDI CC) or page 0 (notes, choke, channel, scale). */
    void showCcPage (bool show)
    {
        ccPage = show;
        pageTabs[show ? 1 : 0].setToggleState (true, juce::dontSendNotification);

        channelBox.setVisible (! show);
        for (auto& b : scaleBtns)
            b.setVisible (! show);
        for (auto& b : noteBoxes)
            b.setVisible (! show);
        for (auto& b : chokeBoxes)
            b.setVisible (! show);
        resetBtn.setVisible (! show);
        tradoLinkBtn.setVisible (show);
        clearAllBtn.setVisible (show);
        ccViewport.setVisible (show);
        if (show)
            refreshCc();
        resized();
        repaint();
    }

    bool isCcPageShown() const noexcept { return ccPage; }

    /** Message thread (editor timer while visible): rebuilds the table when the map changed, tracks Last CC. */
    void refreshCc()
    {
        if (ccHooks.map == nullptr)
            return;

        std::vector<CcRow> now;
        for (int slot = 0; slot < reza::dsp::kMaxCcMappings; ++slot)
        {
            reza::dsp::CcEntry e;
            if (! ccHooks.map->entryAt (slot, e))
                continue;
            const auto& d = e.kind == reza::dsp::CcKind::Master
                                ? kMasterParamDescs[static_cast<std::size_t> (e.param)]
                                : kVoiceParamDescs[static_cast<std::size_t> (e.param)];
            now.push_back ({ e.cc, juce::String (d.label), e.kind == reza::dsp::CcKind::Master ? "master" : "selected voice" });
        }
        if (! (now == ccTable.rows))
        {
            ccTable.rows = std::move (now);
            layoutCcTable();
            clearAllBtn.setEnabled (! ccTable.rows.empty());
            repaint();
        }

        if (ccHooks.lastCc)
        {
            const auto snap = ccHooks.lastCc();
            const bool changed = snap.valid != lastShown.valid || snap.seq != lastShown.seq || snap.cc != lastShown.cc
                                 || snap.value != lastShown.value || snap.channel != lastShown.channel;
            const auto nowMs = juce::Time::getMillisecondCounter();
            if (changed)
            {
                lastShown = snap;
                lastFlashUntilMs = snap.valid ? nowMs + 150u : 0u;
                repaint (lastBarBounds());
            }
            else if (lastFlashing)
            {
                if (static_cast<std::int32_t> (lastFlashUntilMs - nowMs) <= 0)
                    repaint (lastBarBounds());
            }
            lastFlashing = static_cast<std::int32_t> (lastFlashUntilMs - nowMs) > 0;
        }
    }

    /** The text of the Last CC line, as drawn. */
    juce::String getLastCcText() const
    {
        if (! lastShown.valid)
            return "Last CC: none yet";
        return "Last CC: " + juce::String (lastShown.cc) + " = " + juce::String (lastShown.value)
               + " (ch " + juce::String (lastShown.channel) + ")";
    }

#ifdef REZA_UI_SNAPSHOT
    /** Presses the buttons as a click would (snapshot tool). */
    void pressTradoLink() { tradoLinkBtn.onClick(); }
    void pressClearAll() { clearAllBtn.onClick(); }
#endif
    int getCcRowCount() const noexcept { return static_cast<int> (ccTable.rows.size()); }

    void setCurrentUiScale (float scale)
    {
        currentScale = normalizeUiScale (scale);
        for (std::size_t i = 0; i < kAllowedUiScales.size(); ++i)
            scaleBtns[i].setToggleState (std::fabs (kAllowedUiScales[i] - currentScale) < 0.01f, juce::dontSendNotification);
    }

    void refreshFromBank()
    {
        channelBox.setSelectedId (paramBank.getMidiChannel() + 1, juce::dontSendNotification);
        for (int v = 0; v < kNumVoices; ++v)
        {
            const auto vu = static_cast<std::size_t> (v);
            noteBoxes[vu].setSelectedId (paramBank.getMidiNote (v) + 1, juce::dontSendNotification);
            chokeBoxes[vu].setSelectedId (paramBank.getChokeGroup (v) + 1, juce::dontSendNotification);
        }
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        // Dark modal scrim
        g.fillAll (juce::Colour (0xcc0e0c10));

        const auto card = getCardBounds().toFloat();
        g.setColour (Palette::bgRack);
        g.fillRoundedRectangle (card, 12.0f);
        g.setColour (Palette::borderBright);
        g.drawRoundedRectangle (card.reduced (0.5f), 12.0f, 1.2f);

        // Header
        auto header = getCardBounds().reduced (20, 14).removeFromTop (28);
        g.setColour (Palette::textPrimary);
        g.setFont (juce::FontOptions (15.0f, juce::Font::bold));
        g.drawText ("KIT & MIDI SETTINGS", header, juce::Justification::centredLeft);

        g.setColour (Palette::borderSubtle);
        g.drawHorizontalLine (header.getBottom() + 6, card.getX() + 18.0f, card.getRight() - 18.0f);

        if (ccPage)
        {
            paintCcPage (g);
            return;
        }

        // MIDI Channel & UI Scale row
        const int chRowY = header.getBottom() + 16;
        g.setColour (Palette::textSecondary);
        g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
        g.drawText ("MIDI Input Channel", getCardBounds().getX() + 20, chRowY, 150, 26, juce::Justification::centredLeft);
        g.drawText ("UI Scale", getCardBounds().getX() + 432, chRowY, 74, 26, juce::Justification::centredLeft);

        // Column headers for Bank A (left) and Bank B (right)
        const int colHeaderY = chRowY + 38;
        const int leftX = getCardBounds().getX() + 20;
        const int rightX = getCardBounds().getX() + 432;
        const int rowStartY = colHeaderY + 20;
        const int rowH = 30;

        for (int bank = 0; bank < kNumBanks; ++bank)
        {
            const int baseX = (bank == 0) ? leftX : rightX;
            g.setColour (Palette::textMuted);
            g.setFont (juce::FontOptions (10.5f, juce::Font::bold));
            g.drawText (bank == 0 ? "BANK A (1-8)" : "BANK B (9-16)", baseX, colHeaderY, 130, 16, juce::Justification::centredLeft);
            g.drawText ("NOTE", baseX + 126, colHeaderY, 120, 16, juce::Justification::centredLeft);
            g.drawText ("CHOKE", baseX + 260, colHeaderY, 110, 16, juce::Justification::centredLeft);

            for (int slot = 0; slot < kVoicesPerBank; ++slot)
            {
                const int v = bank * kVoicesPerBank + slot;
                const int y = rowStartY + slot * rowH;
                const auto col = voiceColour (v);
                g.setColour (col);
                g.fillEllipse (static_cast<float> (baseX + 2), static_cast<float> (y + 9), 8.0f, 8.0f);

                g.setColour (Palette::textPrimary);
                g.setFont (juce::FontOptions (12.0f));
                g.drawText (kVoiceInfo[static_cast<std::size_t> (v)].name,
                            baseX + 16, y, 106, 26, juce::Justification::centredLeft);
            }
        }
    }

    void resized() override
    {
        const auto card = getCardBounds();
        const int leftX = card.getX() + 20;
        const int rightX = card.getX() + 432;
        const int chRowY = card.getY() + 14 + 28 + 16;

        channelBox.setBounds (leftX + 166, chRowY, 160, 26);

        const int scaleStartX = rightX + 82;
        const int scaleBtnW = 54;
        for (std::size_t i = 0; i < scaleBtns.size(); ++i)
            scaleBtns[i].setBounds (scaleStartX + static_cast<int> (i) * (scaleBtnW + 4), chRowY, scaleBtnW, 26);

        const int rowStartY = chRowY + 38 + 20;
        const int rowH = 30;
        for (int v = 0; v < kNumVoices; ++v)
        {
            const int bank = v / kVoicesPerBank;
            const int slot = v % kVoicesPerBank;
            const int baseX = (bank == 0) ? leftX : rightX;
            const auto vu = static_cast<std::size_t> (v);
            const int y = rowStartY + slot * rowH;
            noteBoxes[vu].setBounds (baseX + 126, y + 1, 126, 24);
            chokeBoxes[vu].setBounds (baseX + 260, y + 1, 112, 24);
        }

        const int footerY = card.getBottom() - 46;
        resetBtn.setBounds (leftX, footerY, 148, 28);
        doneBtn.setBounds (card.getRight() - 104, footerY, 84, 28);

        // Page tabs in the header, right-aligned
        const int tabW = 104;
        pageTabs[1].setBounds (card.getRight() - 20 - tabW, card.getY() + 16, tabW, 24);
        pageTabs[0].setBounds (pageTabs[1].getX() - 6 - tabW, card.getY() + 16, tabW, 24);

        // MIDI CC page: buttons row, table, Last CC bar (painted)
        tradoLinkBtn.setBounds (leftX, chRowY + 32, 124, 26);
        clearAllBtn.setBounds (tradoLinkBtn.getRight() + 8, chRowY + 32, 96, 26);
        const int vpY = chRowY + 88;
        ccViewport.setBounds (leftX, vpY, card.getWidth() - 40, lastBarBounds().getY() - 8 - vpY);
        layoutCcTable();
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (! getCardBounds().contains (e.getPosition()))
        {
            if (onClose)
                onClose();
        }
    }

private:
    struct CcRow
    {
        int cc = 0;
        juce::String dest;
        juce::String scope;
        bool operator== (const CcRow& o) const { return cc == o.cc && dest == o.dest && scope == o.scope; }
    };

    /** Rows of the CC table: `CC pill | destination | scope | x`. Painted, one hit zone for the x. */
    class CcTable final : public juce::Component
    {
    public:
        static constexpr int kRowH = 24;
        std::vector<CcRow> rows;
        std::function<void (int)> onRemove;

        void paint (juce::Graphics& g) override
        {
            const auto times = juce::String::fromUTF8 ("\xc3\x97");
            for (std::size_t i = 0; i < rows.size(); ++i)
            {
                const int y = static_cast<int> (i) * kRowH;
                const auto& r = rows[i];
                if (i % 2 == 0)
                {
                    g.setColour (Palette::bgControl);
                    g.fillRoundedRectangle (0.0f, static_cast<float> (y), static_cast<float> (getWidth()), static_cast<float> (kRowH), 4.0f);
                }
                const juce::Rectangle<float> pill (10.0f, static_cast<float> (y + 5), 40.0f, 14.0f);
                g.setColour (Palette::accentCoral.withAlpha (0.14f));
                g.fillRoundedRectangle (pill, 7.0f);
                g.setColour (Palette::accentCoralDim);
                g.drawRoundedRectangle (pill.reduced (0.5f), 7.0f, 1.0f);
                g.setColour (Palette::accentCoral);
                g.setFont (juce::FontOptions (9.5f, juce::Font::bold));
                g.drawText ("CC" + juce::String (r.cc), pill, juce::Justification::centred);

                g.setColour (Palette::textPrimary);
                g.setFont (juce::FontOptions (12.0f));
                g.drawText (r.dest, 112, y, 200, kRowH, juce::Justification::centredLeft);
                g.setColour (Palette::textSecondary);
                g.setFont (juce::FontOptions (10.5f));
                g.drawText (r.scope, 330, y, 160, kRowH, juce::Justification::centredLeft);
                g.setColour (Palette::textMuted);
                g.setFont (juce::FontOptions (14.0f));
                g.drawText (times, removeZone (y), juce::Justification::centred);
            }
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            const int i = e.y / kRowH;
            if (i >= 0 && i < static_cast<int> (rows.size()) && removeZone (i * kRowH).contains (e.getPosition()) && onRemove)
                onRemove (rows[static_cast<std::size_t> (i)].cc);
        }

    private:
        juce::Rectangle<int> removeZone (int y) const { return { getWidth() - 40, y, 32, kRowH }; }
    };

    void paintCcPage (juce::Graphics& g)
    {
        const auto card = getCardBounds();
        const int x = card.getX() + 20;
        const int right = card.getRight() - 20;
        const int top = card.getY() + 14 + 28 + 16;

        // Section title, count on the right
        g.setColour (Palette::accentCoral);
        g.fillRect (static_cast<float> (x), static_cast<float> (top + 4), 3.0f, 14.0f);
        g.setColour (Palette::textPrimary);
        g.setFont (juce::FontOptions (13.0f, juce::Font::bold));
        g.drawText ("MIDI CC", x + 12, top, 140, 22, juce::Justification::centredLeft);
        g.setColour (Palette::textMuted);
        g.setFont (juce::FontOptions (11.0f));
        g.drawText (juce::String (static_cast<int> (ccTable.rows.size())) + " of " + juce::String (reza::dsp::kMaxCcMappings) + " used",
                    right - 160, top, 160, 22, juce::Justification::centredRight);

        // Hint next to the buttons: what Trado Link leaves in the map
        juce::String hint = "Trado Link replaces the map: ";
        for (std::size_t i = 0; i < reza::dsp::kTradoLinkPreset.size(); ++i)
        {
            const auto& e = reza::dsp::kTradoLinkPreset[i];
            hint << (i > 0 ? " - " : "") << e.cc << " " << kVoiceParamDescs[static_cast<std::size_t> (e.param)].label;
        }
        g.setColour (Palette::textMuted);
        g.setFont (juce::FontOptions (10.5f));
        g.drawText (hint, clearAllBtn.getRight() + 14, clearAllBtn.getY(), right - clearAllBtn.getRight() - 14,
                    clearAllBtn.getHeight(), juce::Justification::centredLeft);

        // Table header
        g.setColour (Palette::textMuted);
        g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
        const int hy = ccViewport.getY() - 18;
        g.drawText ("CC", x + 10, hy, 60, 16, juce::Justification::centredLeft);
        g.drawText ("DESTINATION", x + 112, hy, 200, 16, juce::Justification::centredLeft);

        if (ccTable.rows.empty())
        {
            g.setColour (Palette::textMuted);
            g.setFont (juce::FontOptions (11.5f));
            g.drawText ("No CC assigned. Press Trado Link, or right-click a knob and choose MIDI Learn...",
                        ccViewport.getBounds(), juce::Justification::centred);
        }

        // Last CC line
        const auto bar = lastBarBounds().toFloat();
        g.setColour (Palette::bgWell);
        g.fillRoundedRectangle (bar, 5.0f);
        const bool flash = lastShown.valid && static_cast<std::int32_t> (lastFlashUntilMs - juce::Time::getMillisecondCounter()) > 0;
        g.setColour (! lastShown.valid ? Palette::ledGreen.withAlpha (0.25f)
                                       : (flash ? Palette::ledGreen.brighter (0.5f) : Palette::ledGreen));
        g.fillEllipse (bar.getX() + 12.0f, bar.getCentreY() - 3.5f, 7.0f, 7.0f);
        g.setColour (Palette::textSecondary);
        g.setFont (juce::FontOptions (12.0f));
        g.drawText (getLastCcText(), bar.withTrimmedLeft (36.0f), juce::Justification::centredLeft);
        g.setColour (Palette::textMuted);
        g.setFont (juce::FontOptions (10.5f));
        g.drawText ("updates with every CC, assigned or not", bar.withTrimmedRight (12.0f), juce::Justification::centredRight);
    }

    juce::Rectangle<int> lastBarBounds() const
    {
        const auto card = getCardBounds();
        return { card.getX() + 20, card.getBottom() - 84, card.getWidth() - 40, 28 };
    }

    void layoutCcTable()
    {
        ccTable.setSize (ccViewport.getMaximumVisibleWidth(),
                         std::max (ccViewport.getHeight(), static_cast<int> (ccTable.rows.size()) * CcTable::kRowH));
        ccTable.repaint();
    }

    juce::Rectangle<int> getCardBounds() const
    {
        return getLocalBounds().withSizeKeepingCentre (824, 424);
    }

    reza::ParamBank& paramBank;
    std::function<void()> onClose;
    std::function<void (float)> onUiScale;
    std::function<void (const std::string&)> onBeginUndo;
    std::function<void()> onCommitUndo;

    float currentScale = 1.00f;
    juce::ComboBox channelBox;
    std::array<juce::TextButton, kAllowedUiScales.size()> scaleBtns;
    std::array<juce::ComboBox, kNumVoices> noteBoxes;
    std::array<juce::ComboBox, kNumVoices> chokeBoxes;
    juce::TextButton resetBtn;
    juce::TextButton doneBtn;

    // MIDI CC page
    bool ccPage = false;
    CcHooks ccHooks;
    std::array<juce::TextButton, 2> pageTabs;
    juce::TextButton tradoLinkBtn;
    juce::TextButton clearAllBtn;
    juce::Viewport ccViewport;
    CcTable ccTable;
    reza::dsp::LastCcSnapshot lastShown;
    std::uint32_t lastFlashUntilMs = 0;
    bool lastFlashing = false;
};

} // namespace reza::ui
