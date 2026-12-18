#pragma once

#include <JuceHeader.h>
#include "../RezaEngineUi.h"
#include "../RezaFactoryKits.h"
#include "../RezaParams.h"
#include "RezaTheme.h"
#include "UserPresets.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <set>
#include <string>
#include <vector>

namespace reza::ui
{

/**
 * Neo-Analog modal Preset Browser overlay:
 * Live search (name/tags/engine), source chips (All/Factory/User/Favorites), engine chips
 * (ALL / CLUB / WARM / PCM / SNAP / MIX) and an engine badge on every row,
 * persistent star favorites,
 * keyboard navigation (Up/Down/Enter/Esc), and kit/folder actions.
 */
class PresetBrowserOverlay final : public juce::Component,
                                   private juce::ListBoxModel,
                                   private juce::TextEditor::Listener
{
public:
    enum class SourceFilter { All = 0, Factory, User, Favorites };

    struct Callbacks
    {
        std::function<void (int factoryIndex)> onLoadFactoryKit;
        std::function<void (const juce::File& file, const juce::String& fallbackName)> onLoadUserKit;
        std::function<void()> onSaveKitAs;
        std::function<void()> onOpenKitsFolder;
        std::function<void()> onClose;
        std::function<std::string()> getActiveKitName;
    };

    explicit PresetBrowserOverlay (Callbacks cb)
        : callbacks (std::move (cb))
    {
        setWantsKeyboardFocus (true);

        // Search box
        searchBox.setTextToShowWhenEmpty ("Search kits by name, style, or engine...", Palette::textMuted);
        searchBox.setColour (juce::TextEditor::backgroundColourId, Palette::bgWell);
        searchBox.setColour (juce::TextEditor::textColourId, Palette::textPrimary);
        searchBox.setColour (juce::TextEditor::outlineColourId, Palette::borderBright);
        searchBox.setColour (juce::TextEditor::focusedOutlineColourId, Palette::accentCoral);
        searchBox.setColour (juce::CaretComponent::caretColourId, Palette::accentCoral);
        searchBox.setFont (juce::FontOptions (13.0f));
        searchBox.setJustification (juce::Justification::centredLeft);
        searchBox.setIndents (10, 0);
        searchBox.addListener (this);
        searchBox.onEscapeKey = [this] { closeOverlay(); };
        searchBox.onReturnKey = [this] { loadHighlightedAndClose(); };
        addAndMakeVisible (searchBox);

        clearSearchBtn.setButtonText ("x");
        clearSearchBtn.setTooltip ("Clear search filter");
        clearSearchBtn.onClick = [this]
        {
            searchBox.clear();
            rebuildFilteredList();
            searchBox.grabKeyboardFocus();
        };
        addChildComponent (clearSearchBtn);

        closeBtn.setButtonText ("X");
        closeBtn.setTooltip ("Close Preset Browser (Esc)");
        closeBtn.onClick = [this] { closeOverlay(); };
        addAndMakeVisible (closeBtn);

        // Source filter chips
        const char* srcLabels[4] = { "ALL", "FACTORY", "USER", "FAVORITES" };
        for (int i = 0; i < 4; ++i)
        {
            auto& b = sourceBtns[static_cast<std::size_t> (i)];
            b.setButtonText (srcLabels[i]);
            b.setClickingTogglesState (false);
            b.setColour (juce::TextButton::buttonColourId, Palette::bgControl);
            b.setColour (juce::TextButton::buttonOnColourId, Palette::accentCoral);
            b.setColour (juce::TextButton::textColourOffId, Palette::textSecondary);
            b.setColour (juce::TextButton::textColourOnId, Palette::bgDeep);
            b.onClick = [this, i]
            {
                sourceFilter = static_cast<SourceFilter> (i);
                updateChipStates();
                rebuildFilteredList();
            };
            addAndMakeVisible (b);
        }

        // Engine chips: ALL | CLUB | WARM | PCM | SNAP | MIX, each with the accent of its engine
        for (int i = 0; i < engineui::kNumEngineChips; ++i)
        {
            auto& b = engineBtns[static_cast<std::size_t> (i)];
            const auto accent = engineChipColour (i);
            b.setButtonText (engineui::engineChipLabel (i));
            b.setClickingTogglesState (false);
            b.setTooltip (i == engineui::kEngineChipAll ? "Show kits of every engine"
                        : i == engineui::kEngineChipMix ? "Show kits that mix engines"
                                                        : juce::String ("Show only ") + engineui::engineChipLabel (i) + " kits");
            b.setColour (juce::TextButton::buttonColourId, Palette::bgControl);
            b.setColour (juce::TextButton::buttonOnColourId, accent);
            b.setColour (juce::TextButton::textColourOffId, accent);
            b.setColour (juce::TextButton::textColourOnId, Palette::bgDeep);
            b.onClick = [this, i]
            {
                engineFilter = i;
                updateChipStates();
                rebuildFilteredList();
            };
            addAndMakeVisible (b);
        }

        // Preset ListBox
        listBox.setModel (this);
        listBox.setRowHeight (36);
        listBox.setColour (juce::ListBox::backgroundColourId, Palette::bgWell);
        listBox.setColour (juce::ListBox::outlineColourId, Palette::borderSubtle);
        listBox.setOutlineThickness (1);
        listBox.setWantsKeyboardFocus (false);
        addAndMakeVisible (listBox);

        // Footer action buttons
        saveAsBtn.setButtonText ("Save Kit As...");
        saveAsBtn.setColour (juce::TextButton::buttonColourId, Palette::accentCoral);
        saveAsBtn.setColour (juce::TextButton::textColourOffId, Palette::bgDeep);
        saveAsBtn.onClick = [this]
        {
            if (callbacks.onSaveKitAs)
                callbacks.onSaveKitAs();
        };
        addAndMakeVisible (saveAsBtn);

        deleteBtn.setButtonText ("Delete");
        deleteBtn.setTooltip ("Delete selected User kit (.rezakit)");
        deleteBtn.onClick = [this] { deleteSelectedUserKit(); };
        addAndMakeVisible (deleteBtn);

        openKitsBtn.setButtonText ("Open Kits Folder...");
        openKitsBtn.onClick = [this]
        {
            if (callbacks.onOpenKitsFolder)
                callbacks.onOpenKitsFolder();
        };
        addAndMakeVisible (openKitsBtn);

        updateChipStates();
        refreshCatalogue();
    }

    void openOverlay()
    {
        refreshCatalogue();
        setVisible (true);
        toFront (true);
        searchBox.grabKeyboardFocus();
        searchBox.selectAll();
    }

#ifdef REZA_UI_SNAPSHOT
    /** Selects an engine chip (snapshot tool). */
    void setEngineFilter (int chip)
    {
        engineFilter = std::clamp (chip, 0, engineui::kNumEngineChips - 1);
        updateChipStates();
        rebuildFilteredList();
    }
#endif

    void refreshCatalogue()
    {
        favoriteKeys = loadFavoriteKitKeys();
        allEntries.clear();

        // 1. Factory kits
        const int numFactory = static_cast<int> (factory_kits::all().size());
        for (int i = 0; i < numFactory; ++i)
        {
            const auto& fk = factory_kits::all()[static_cast<std::size_t> (i)];
            Entry e;
            e.isFactory = true;
            e.factoryIndex = i;
            e.name = juce::String (fk.name);
            e.tags = juce::String::fromUTF8 (factoryKitStyleTags (i));
            e.key = "factory:" + std::string (fk.name);
            e.engineTag = fk.engine;
            allEntries.push_back (std::move (e));
        }

        // 2. User kits (.rezakit)
        const auto userKits = listUserKits();
        for (const auto& uk : userKits)
        {
            Entry e;
            e.isFactory = false;
            e.factoryIndex = -1;
            e.name = uk.name;
            e.file = uk.file;
            e.key = "user:" + uk.name.toStdString();

            KitSnapshot snap;
            std::string xmlName;
            if (loadUserKitFile (uk.file, snap, xmlName))
            {
                if (! xmlName.empty())
                    e.name = juce::String (xmlName);
                e.tags = "User Kit";
                e.engineTag = engineui::kitEngineTag (engineui::kitEngines (snap));
            }
            else
            {
                e.tags = "User Kit (Legacy/Invalid XML)";
            }
            allEntries.push_back (std::move (e));
        }

        rebuildFilteredList();
    }

    void paint (juce::Graphics& g) override
    {
        // Modal backdrop scrim
        g.fillAll (juce::Colour (0xcc0e0c10));

        const auto card = getCardBounds().toFloat();
        g.setColour (Palette::bgRack);
        g.fillRoundedRectangle (card, 12.0f);
        g.setColour (Palette::borderBright);
        g.drawRoundedRectangle (card.reduced (0.5f), 12.0f, 1.2f);

        // Top coral accent line
        g.setColour (Palette::accentCoral.withAlpha (0.85f));
        g.fillRoundedRectangle (card.getX() + 18.0f, card.getY() + 1.0f, card.getWidth() - 36.0f, 2.5f, 1.2f);

        // Header title + count
        auto header = getCardBounds().reduced (20, 14).removeFromTop (28);
        g.setColour (Palette::textPrimary);
        g.setFont (juce::FontOptions (15.5f, juce::Font::bold));
        g.drawText ("PRESET BROWSER", header.withWidth (190), juce::Justification::centredLeft);

        // "22 kits · 4 engines": the kits that pass the filters and the engines the catalogue covers
        std::set<std::string> catalogueEngines;
        for (const auto& e : allEntries)
            if (! e.engineTag.empty() && e.engineTag != "MIX")
                catalogueEngines.insert (e.engineTag);
        const int numEngines = static_cast<int> (catalogueEngines.size());
        const juce::String countText = juce::String (static_cast<int> (filteredIndices.size()))
            + (filteredIndices.size() == 1 ? " kit" : " kits")
            + juce::String::fromUTF8 (" \xc2\xb7 ") + juce::String (numEngines) + (numEngines == 1 ? " engine" : " engines");
        g.setColour (Palette::textMuted);
        g.setFont (juce::FontOptions (11.5f, juce::Font::bold));
        g.drawText (countText, header.withTrimmedLeft (192).withTrimmedRight (42), juce::Justification::centredLeft);

        // "ENGINE" caption before the engine chips
        g.setColour (Palette::textMuted);
        g.setFont (juce::FontOptions (9.6f, juce::Font::bold));
        g.drawText ("ENGINE", engineBtns[0].getBounds().translated (-56, 0).withWidth (52),
                    juce::Justification::centredRight, false);

        // Footer divider
        const int footerTop = getCardBounds().getBottom() - 52;
        g.setColour (Palette::borderSubtle);
        g.drawHorizontalLine (footerTop, card.getX() + 18.0f, card.getRight() - 18.0f);
    }

    void resized() override
    {
        const auto card = getCardBounds();
        auto inner = card.reduced (20, 14);

        auto header = inner.removeFromTop (28);
        closeBtn.setBounds (header.removeFromRight (28));

        inner.removeFromTop (10);

        // Search bar row
        auto searchRow = inner.removeFromTop (30);
        searchBox.setBounds (searchRow);
        clearSearchBtn.setBounds (searchRow.getRight() - 26, searchRow.getY() + 3, 22, 24);

        inner.removeFromTop (10);

        // Source chips row
        auto srcRow = inner.removeFromTop (24);
        const int srcWidths[4] = { 54, 78, 62, 86 };
        for (int i = 0; i < 4; ++i)
        {
            sourceBtns[static_cast<std::size_t> (i)].setBounds (srcRow.removeFromLeft (srcWidths[i]));
            srcRow.removeFromLeft (6);
        }

        // Engine chips, right-aligned on the same row
        for (int i = engineui::kNumEngineChips - 1; i >= 0; --i)
        {
            engineBtns[static_cast<std::size_t> (i)].setBounds (srcRow.removeFromRight (i == 0 ? 42 : 46));
            srcRow.removeFromRight (5);
        }

        inner.removeFromTop (10);

        // Footer row
        auto footer = inner.removeFromBottom (32);
        inner.removeFromBottom (14);

        saveAsBtn.setBounds (footer.removeFromLeft (118));
        footer.removeFromLeft (8);
        deleteBtn.setBounds (footer.removeFromLeft (72));

        openKitsBtn.setBounds (footer.removeFromRight (144));

        // Preset list fills remaining center
        listBox.setBounds (inner);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (! getCardBounds().contains (e.getPosition()))
            closeOverlay();
    }

    bool keyPressed (const juce::KeyPress& key) override
    {
        return handleNavigationKey (key);
    }

    bool keyPressedFromChild (const juce::KeyPress& key)
    {
        return handleNavigationKey (key);
    }

private:
    struct Entry
    {
        bool isFactory = true;
        int factoryIndex = -1;
        juce::String name;
        juce::String tags;
        juce::File file;
        std::string key;
        std::string engineTag; // "club", "warm", "pcm", "snap", "reza", "MIX"; empty when the kit file cannot be read
    };

    class SearchTextEditor final : public juce::TextEditor
    {
    public:
        std::function<bool (const juce::KeyPress&)> onNavKey;

        bool keyPressed (const juce::KeyPress& key) override
        {
            if (key == juce::KeyPress::upKey || key == juce::KeyPress::downKey
                || key == juce::KeyPress::escapeKey || key == juce::KeyPress::returnKey)
            {
                if (onNavKey && onNavKey (key))
                    return true;
            }
            return juce::TextEditor::keyPressed (key);
        }
    };

    juce::Rectangle<int> getCardBounds() const
    {
        return getLocalBounds().withSizeKeepingCentre (740, 504);
    }

    bool handleNavigationKey (const juce::KeyPress& key)
    {
        if (key == juce::KeyPress::escapeKey)
        {
            closeOverlay();
            return true;
        }
        if (key == juce::KeyPress::returnKey)
        {
            loadHighlightedAndClose();
            return true;
        }
        if (key == juce::KeyPress::upKey || key == juce::KeyPress::downKey)
        {
            const int count = static_cast<int> (filteredIndices.size());
            if (count <= 0)
                return true;
            int row = listBox.getSelectedRow();
            if (row < 0)
                row = 0;
            else
                row = std::clamp (row + (key == juce::KeyPress::downKey ? 1 : -1), 0, count - 1);

            listBox.selectRow (row);
            listBox.scrollToEnsureRowIsOnscreen (row);
            updateDeleteButtonState();
            return true;
        }
        return false;
    }

    void textEditorTextChanged (juce::TextEditor&) override
    {
        clearSearchBtn.setVisible (searchBox.getText().isNotEmpty());
        rebuildFilteredList();
    }

    void updateChipStates()
    {
        for (int i = 0; i < 4; ++i)
            sourceBtns[static_cast<std::size_t> (i)].setToggleState (static_cast<int> (sourceFilter) == i, juce::dontSendNotification);
        for (int i = 0; i < engineui::kNumEngineChips; ++i)
            engineBtns[static_cast<std::size_t> (i)].setToggleState (engineFilter == i, juce::dontSendNotification);
    }

    /** Chip colour: the engine accent; ALL and MIX stay neutral. */
    static juce::Colour engineChipColour (int chip) noexcept
    {
        if (chip <= engineui::kEngineChipAll)
            return Palette::textPrimary;
        if (chip >= engineui::kEngineChipMix)
            return Palette::textSecondary;
        return engineColour (static_cast<Model> (chip - 1));
    }

    static juce::Colour engineTagColour (const std::string& tag) noexcept
    {
        for (int c = 1; c < engineui::kEngineChipMix; ++c)
            if (tag == engineui::engineChipTag (c))
                return engineChipColour (c);
        return Palette::textSecondary;
    }

    void rebuildFilteredList()
    {
        const juce::String query = searchBox.getText().trim().toLowerCase();
        filteredIndices.clear();

        for (std::size_t i = 0; i < allEntries.size(); ++i)
        {
            const auto& e = allEntries[i];
            const bool isFav = (favoriteKeys.count (e.key) > 0);

            if (sourceFilter == SourceFilter::Factory && ! e.isFactory)
                continue;
            if (sourceFilter == SourceFilter::User && e.isFactory)
                continue;
            if (sourceFilter == SourceFilter::Favorites && ! isFav)
                continue;
            if (! engineui::engineChipMatches (engineFilter, e.engineTag.c_str()))
                continue;

            if (query.isNotEmpty())
            {
                const juce::String searchable = (e.name + " " + e.tags + " " + e.engineTag).toLowerCase();
                if (! searchable.contains (query))
                    continue;
            }

            filteredIndices.push_back (i);
        }

        listBox.updateContent();

        // Highlight active kit if visible, otherwise row 0
        int rowToSelect = filteredIndices.empty() ? -1 : 0;
        if (callbacks.getActiveKitName)
        {
            const juce::String activeName (callbacks.getActiveKitName());
            for (int r = 0; r < static_cast<int> (filteredIndices.size()); ++r)
            {
                if (allEntries[filteredIndices[static_cast<std::size_t> (r)]].name == activeName)
                {
                    rowToSelect = r;
                    break;
                }
            }
        }
        if (rowToSelect >= 0)
        {
            listBox.selectRow (rowToSelect);
            listBox.scrollToEnsureRowIsOnscreen (rowToSelect);
        }
        else
        {
            listBox.deselectAllRows();
        }

        updateDeleteButtonState();
        repaint();
    }

    void updateDeleteButtonState()
    {
        const int row = listBox.getSelectedRow();
        bool canDelete = false;
        if (row >= 0 && row < static_cast<int> (filteredIndices.size()))
            canDelete = ! allEntries[filteredIndices[static_cast<std::size_t> (row)]].isFactory;
        deleteBtn.setEnabled (canDelete);
        deleteBtn.setAlpha (canDelete ? 1.0f : 0.42f);
    }

    void loadRow (int row)
    {
        if (row < 0 || row >= static_cast<int> (filteredIndices.size()))
            return;

        const auto& e = allEntries[filteredIndices[static_cast<std::size_t> (row)]];
        if (e.isFactory)
        {
            if (callbacks.onLoadFactoryKit)
                callbacks.onLoadFactoryKit (e.factoryIndex);
        }
        else
        {
            if (callbacks.onLoadUserKit)
                callbacks.onLoadUserKit (e.file, e.name);
        }
        listBox.repaint();
    }

    void loadHighlightedAndClose()
    {
        const int row = listBox.getSelectedRow();
        if (row >= 0 && row < static_cast<int> (filteredIndices.size()))
            loadRow (row);
        closeOverlay();
    }

    void toggleFavoriteForRow (int row)
    {
        if (row < 0 || row >= static_cast<int> (filteredIndices.size()))
            return;
        const auto& key = allEntries[filteredIndices[static_cast<std::size_t> (row)]].key;
        if (favoriteKeys.count (key) > 0)
            favoriteKeys.erase (key);
        else
            favoriteKeys.insert (key);
        saveFavoriteKitKeys (favoriteKeys);
        if (sourceFilter == SourceFilter::Favorites)
            rebuildFilteredList();
        else
            listBox.repaintRow (row);
    }

    void deleteSelectedUserKit()
    {
        const int row = listBox.getSelectedRow();
        if (row < 0 || row >= static_cast<int> (filteredIndices.size()))
            return;
        const auto& e = allEntries[filteredIndices[static_cast<std::size_t> (row)]];
        if (e.isFactory)
            return;

        if (deleteUserKitFile (e.file))
        {
            favoriteKeys.erase (e.key);
            saveFavoriteKitKeys (favoriteKeys);
            refreshCatalogue();
        }
    }

    void closeOverlay()
    {
        if (callbacks.onClose)
            callbacks.onClose();
    }

    // ---- ListBoxModel ----
    int getNumRows() override { return static_cast<int> (filteredIndices.size()); }

    void paintListBoxItem (int rowNumber,
                           juce::Graphics& g,
                           int width,
                           int height,
                           bool rowIsSelected) override
    {
        if (rowNumber < 0 || rowNumber >= static_cast<int> (filteredIndices.size()))
            return;

        const auto& e = allEntries[filteredIndices[static_cast<std::size_t> (rowNumber)]];
        const bool isFav = (favoriteKeys.count (e.key) > 0);
        const bool isActive = callbacks.getActiveKitName
            && (juce::String (callbacks.getActiveKitName()) == e.name);

        const auto rowRect = juce::Rectangle<float> (0.0f, 0.0f, static_cast<float> (width), static_cast<float> (height));
        if (rowIsSelected)
        {
            g.setColour (Palette::accentCoral.withAlpha (0.16f));
            g.fillRect (rowRect);
            g.setColour (Palette::accentCoral);
            g.fillRect (0.0f, 2.0f, 3.0f, static_cast<float> (height - 4));
        }
        else if (rowNumber % 2 == 1)
        {
            g.setColour (Palette::bgModule.withAlpha (0.45f));
            g.fillRect (rowRect);
        }

        // Bottom subtle hairline
        g.setColour (Palette::borderSubtle.withAlpha (0.45f));
        g.drawHorizontalLine (height - 1, 8.0f, static_cast<float> (width - 8));

        // 1. Star favorite icon (x: 10..34)
        drawStar (g, juce::Point<float> (22.0f, static_cast<float> (height) * 0.5f), 6.2f, isFav);

        // 2. Kit Name (x: 42..246)
        g.setColour (isActive ? Palette::accentCoral : Palette::textPrimary);
        g.setFont (juce::FontOptions (13.0f, juce::Font::bold));
        g.drawText (e.name, 42, 0, 200, height, juce::Justification::centredLeft, true);

        // 3. Tags / subtitle (x: 248..width - 210)
        const int tagsRight = std::max (260, width - 208);
        g.setColour (Palette::textMuted);
        g.setFont (juce::FontOptions (11.0f));
        g.drawText (e.tags, 246, 0, tagsRight - 246, height, juce::Justification::centredLeft, true);

        // 4a. Engine badge (CLUB / WARM / PCM / SNAP / MIX) in the accent of its engine
        if (! e.engineTag.empty())
        {
            const auto eCol = engineTagColour (e.engineTag);
            const juce::Rectangle<float> engRect (static_cast<float> (width - 66 - 8 - 40),
                                                  static_cast<float> (height - 18) * 0.5f,
                                                  40.0f, 18.0f);
            g.setColour (eCol.withAlpha (0.14f));
            g.fillRoundedRectangle (engRect, 4.0f);
            g.setColour (eCol.withAlpha (0.75f));
            g.drawRoundedRectangle (engRect, 4.0f, 0.9f);
            g.setColour (eCol);
            g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
            g.drawText (juce::String (e.engineTag).toUpperCase(), engRect.toNearestInt(), juce::Justification::centred);
        }

        // 4b. Origin badge (FACTORY / USER)
        const juce::Rectangle<float> origRect (static_cast<float> (width - 66),
                                               static_cast<float> (height - 18) * 0.5f,
                                               56.0f, 18.0f);
        g.setColour (e.isFactory ? Palette::bgDeep : Palette::ledGreen.withAlpha (0.20f));
        g.fillRoundedRectangle (origRect, 4.0f);
        g.setColour (e.isFactory ? Palette::borderSubtle : Palette::ledGreen);
        g.drawRoundedRectangle (origRect, 4.0f, 0.8f);
        g.setColour (e.isFactory ? Palette::textMuted : Palette::ledGreen);
        g.setFont (juce::FontOptions (9.0f, juce::Font::bold));
        g.drawText (e.isFactory ? "FACTORY" : "USER", origRect.toNearestInt(), juce::Justification::centred);
    }

    void listBoxItemClicked (int row, const juce::MouseEvent& e) override
    {
        if (e.x < 38)
        {
            toggleFavoriteForRow (row);
            return;
        }
        listBox.selectRow (row);
        updateDeleteButtonState();
        loadRow (row);
    }

    void listBoxItemDoubleClicked (int row, const juce::MouseEvent& e) override
    {
        if (e.x < 38)
            return;
        loadRow (row);
        closeOverlay();
    }

    void selectedRowsChanged (int) override
    {
        updateDeleteButtonState();
    }

    static void drawStar (juce::Graphics& g, juce::Point<float> c, float r, bool filled)
    {
        juce::Path star;
        const float innerR = r * 0.44f;
        for (int i = 0; i < 10; ++i)
        {
            const float angle = -juce::MathConstants<float>::halfPi
                + static_cast<float> (i) * juce::MathConstants<float>::pi * 0.2f;
            const float rad = (i % 2 == 0) ? r : innerR;
            const float x = c.x + std::cos (angle) * rad;
            const float y = c.y + std::sin (angle) * rad;
            if (i == 0) star.startNewSubPath (x, y);
            else        star.lineTo (x, y);
        }
        star.closeSubPath();

        if (filled)
        {
            g.setColour (Palette::ledAmber);
            g.fillPath (star);
        }
        else
        {
            g.setColour (Palette::textMuted.withAlpha (0.7f));
            g.strokePath (star, juce::PathStrokeType (1.1f));
        }
    }

    Callbacks callbacks;
    SourceFilter sourceFilter = SourceFilter::All;
    int engineFilter = engineui::kEngineChipAll;

    std::vector<Entry> allEntries;
    std::vector<std::size_t> filteredIndices;
    std::set<std::string> favoriteKeys;

    SearchTextEditor searchBox;
    juce::TextButton clearSearchBtn;
    juce::TextButton closeBtn;
    std::array<juce::TextButton, 4> sourceBtns;
    std::array<juce::TextButton, engineui::kNumEngineChips> engineBtns;
    juce::ListBox listBox;

    juce::TextButton saveAsBtn;
    juce::TextButton deleteBtn;
    juce::TextButton openKitsBtn;

    struct SearchNavBinder
    {
        SearchNavBinder (SearchTextEditor& box, PresetBrowserOverlay& owner)
        {
            box.onNavKey = [&owner] (const juce::KeyPress& k) { return owner.keyPressedFromChild (k); };
        }
    } navBinder { searchBox, *this };
};

} // namespace reza::ui
