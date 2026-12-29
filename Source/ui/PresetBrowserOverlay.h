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
#include <cstring>
#include <functional>
#include <set>
#include <string>
#include <vector>

namespace reza::ui
{

/**
 * Neo-Analog modal Kit Browser overlay:
 * Live search (name/genre/character/engine/draft), genre filter dropdown (19 genres),
 * source chips (ALL / FACTORY / YOURS / FAVORITES), engine chips (ALL / CLUB / WARM / PCM / SNAP / REZA / MIX),
 * aligned columns (Kit + DRAFT badge | Genre | Character | Engine | Source, em-dash for empty cells),
 * persistent star favorites, live audition on click/Up/Down, and Cancel (restores prior kit) vs Load.
 */
class PresetBrowserOverlay final : public juce::Component,
                                   private juce::ListBoxModel,
                                   private juce::TextEditor::Listener
{
public:
    enum class SourceFilter { All = 0, Factory, Yours, Favorites };

    struct Callbacks
    {
        std::function<void (int factoryIndex)> onPreviewFactoryKit;
        std::function<void (const juce::File& file, const juce::String& fallbackName)> onPreviewUserKit;
        std::function<void (int factoryIndex)> onCommitFactoryKit;
        std::function<void (const juce::File& file, const juce::String& fallbackName)> onCommitUserKit;
        std::function<void()> onCancel;
        std::function<void()> onSaveKitAs;
        std::function<void()> onOpenKitsFolder;
        std::function<std::string()> getActiveKitName;
    };

    explicit PresetBrowserOverlay (Callbacks cb)
        : callbacks (std::move (cb))
    {
        setWantsKeyboardFocus (true);

        // Search box
        searchBox.setTextToShowWhenEmpty (juce::String::fromUTF8 ("Search kits by name, genre, character, or engine\xe2\x80\xa6"),
                                          Palette::textMuted);
        searchBox.setColour (juce::TextEditor::backgroundColourId, Palette::bgWell);
        searchBox.setColour (juce::TextEditor::textColourId, Palette::textPrimary);
        searchBox.setColour (juce::TextEditor::outlineColourId, Palette::borderBright);
        searchBox.setColour (juce::TextEditor::focusedOutlineColourId, Palette::accentCoral);
        searchBox.setColour (juce::CaretComponent::caretColourId, Palette::accentCoral);
        searchBox.setFont (juce::FontOptions (12.8f));
        searchBox.setJustification (juce::Justification::centredLeft);
        searchBox.setIndents (10, 0);
        searchBox.addListener (this);
        searchBox.onEscapeKey = [this] { cancelOverlay(); };
        searchBox.onReturnKey = [this] { commitHighlighted(); };
        addAndMakeVisible (searchBox);

        clearSearchBtn.setButtonText (juce::String::fromUTF8 ("\xc3\x97"));
        clearSearchBtn.setTooltip ("Clear search filter");
        clearSearchBtn.onClick = [this]
        {
            searchBox.clear();
            clearSearchBtn.setVisible (false);
            rebuildFilteredList();
            searchBox.grabKeyboardFocus();
        };
        addChildComponent (clearSearchBtn);

        genreBox.setTooltip ("Filter kits by genre");
        genreBox.onChange = [this]
        {
            const int id = genreBox.getSelectedId();
            if (id <= 1)
                genreFilter.clear();
            else if (id - 2 < static_cast<int> (genreIds.size()))
                genreFilter = genreIds[static_cast<std::size_t> (id - 2)];
            rebuildFilteredList();
        };
        addAndMakeVisible (genreBox);

        closeBtn.setButtonText (juce::String::fromUTF8 ("\xc3\x97"));
        closeBtn.setTooltip ("Close and restore previous kit (Esc)");
        closeBtn.onClick = [this] { cancelOverlay(); };
        addAndMakeVisible (closeBtn);

        // Source filter chips (aligned with Trado & Casal: Factory / Yours)
        static constexpr const char* srcLabels[4] = { "ALL", "FACTORY", "YOURS", "FAVORITES" };
        static constexpr const char* srcTips[4]   = {
            "Show all kits (Factory and Yours)",
            "Show built-in Factory kits",
            "Show your saved kits (.rezakit)",
            "Show starred favorite kits"
        };
        for (int i = 0; i < 4; ++i)
        {
            auto& b = sourceBtns[static_cast<std::size_t> (i)];
            b.setButtonText (srcLabels[i]);
            b.setTooltip (srcTips[i]);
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

        // Engine chips: ALL | CLUB | WARM | PCM | SNAP | REZA | MIX
        for (int i = 0; i < engineui::kNumEngineChips; ++i)
        {
            auto& b = engineBtns[static_cast<std::size_t> (i)];
            const auto accent = engineChipColour (i);
            b.setButtonText (engineui::engineChipLabel (i));
            b.setClickingTogglesState (false);
            b.setTooltip (i == engineui::kEngineChipAll ? "Show kits of every engine"
                        : i == engineui::kEngineChipMix ? "Show kits that mix multiple engines"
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
        listBox.setRowHeight (34);
        listBox.setColour (juce::ListBox::backgroundColourId, Palette::bgWell);
        listBox.setColour (juce::ListBox::outlineColourId, Palette::borderSubtle);
        listBox.setOutlineThickness (1);
        listBox.setWantsKeyboardFocus (false);
        addAndMakeVisible (listBox);

        // Footer action buttons: left = file actions, right = Cancel / Load
        saveAsBtn.setButtonText (juce::String::fromUTF8 ("Save Kit As\xe2\x80\xa6"));
        saveAsBtn.setTooltip ("Save the current kit to your Kits folder (.rezakit)");
        saveAsBtn.onClick = [this]
        {
            if (callbacks.onSaveKitAs)
                callbacks.onSaveKitAs();
        };
        addAndMakeVisible (saveAsBtn);

        deleteBtn.setButtonText ("Delete");
        deleteBtn.setTooltip ("Delete selected Yours kit (.rezakit)");
        deleteBtn.onClick = [this] { deleteSelectedUserKit(); };
        addAndMakeVisible (deleteBtn);

        openKitsBtn.setButtonText (juce::String::fromUTF8 ("Open Folder\xe2\x80\xa6"));
        openKitsBtn.setTooltip ("Reveal your Reza Kits folder in Finder / Explorer");
        openKitsBtn.onClick = [this]
        {
            if (callbacks.onOpenKitsFolder)
                callbacks.onOpenKitsFolder();
        };
        addAndMakeVisible (openKitsBtn);

        cancelBtn.setButtonText ("Cancel");
        cancelBtn.setTooltip ("Close browser and restore the kit you had before opening it (Esc)");
        cancelBtn.onClick = [this] { cancelOverlay(); };
        addAndMakeVisible (cancelBtn);

        loadBtn.setButtonText ("Load");
        loadBtn.setTooltip ("Keep the selected kit and close (Enter / Double-click)");
        loadBtn.setColour (juce::TextButton::buttonColourId, Palette::accentCoral);
        loadBtn.setColour (juce::TextButton::textColourOffId, Palette::bgDeep);
        loadBtn.onClick = [this] { commitHighlighted(); };
        addAndMakeVisible (loadBtn);

        updateChipStates();
        refreshCatalogue();
    }

    void openOverlay()
    {
        if (callbacks.getActiveKitName)
            openingKitName = juce::String (callbacks.getActiveKitName());
        else
            openingKitName.clear();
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
        genreIds.clear();

        struct GenreMeta { std::string id; juce::String name; int count = 0; };
        std::vector<GenreMeta> genres;

        // 1. Factory kits
        const int numFactory = static_cast<int> (factory_kits::all().size());
        for (int i = 0; i < numFactory; ++i)
        {
            const auto& fk = factory_kits::all()[static_cast<std::size_t> (i)];
            Entry e;
            e.isFactory = true;
            e.factoryIndex = i;
            e.name = juce::String::fromUTF8 (fk.name);
            e.genreId = fk.genreId != nullptr ? fk.genreId : "";
            e.genreName = fk.genreName != nullptr ? juce::String::fromUTF8 (fk.genreName) : juce::String();
            e.tags = juce::String::fromUTF8 (factoryKitStyleTags (i));
            e.key = "factory:" + std::string (fk.name);
            e.engineTag = fk.engine != nullptr ? fk.engine : "";
            e.isDraft = fk.status != nullptr && std::strcmp (fk.status, "draft") == 0;
            allEntries.push_back (std::move (e));

            if (fk.genreId != nullptr && fk.genreId[0] != '\0')
            {
                auto it = std::find_if (genres.begin(), genres.end(), [&] (const GenreMeta& g) { return g.id == fk.genreId; });
                if (it == genres.end())
                    genres.push_back ({ fk.genreId, juce::String::fromUTF8 (fk.genreName), 1 });
                else
                    ++it->count;
            }
        }

        // 2. Yours kits (.rezakit)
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
                    e.name = juce::String::fromUTF8 (xmlName.c_str());
                e.engineTag = engineui::kitEngineTag (engineui::kitEngines (snap));
            }
            else
            {
                e.tags = "Invalid XML";
            }
            allEntries.push_back (std::move (e));
        }

        // Rebuild Genre ComboBox preserving current genreFilter if still present
        genreBox.clear (juce::dontSendNotification);
        genreBox.addItem ("Genre: All", 1);
        int selectedGenreId = 1;
        for (std::size_t i = 0; i < genres.size(); ++i)
        {
            genreIds.push_back (genres[i].id);
            const int itemId = static_cast<int> (i) + 2;
            genreBox.addItem (genres[i].name + " (" + juce::String (genres[i].count) + ")", itemId);
            if (! genreFilter.empty() && genres[i].id == genreFilter)
                selectedGenreId = itemId;
        }
        if (selectedGenreId == 1)
            genreFilter.clear();
        genreBox.setSelectedId (selectedGenreId, juce::dontSendNotification);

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
        g.drawText ("KIT BROWSER", header.withWidth (132), juce::Justification::centredLeft);

        std::set<std::string> catalogueEngines;
        for (const auto& e : allEntries)
            if (! e.engineTag.empty() && e.engineTag != "MIX")
                catalogueEngines.insert (e.engineTag);
        const int numEngines = static_cast<int> (catalogueEngines.size());
        const int totalCount = static_cast<int> (allEntries.size());
        const int shownCount = static_cast<int> (filteredIndices.size());
        const juce::String sep = juce::String::fromUTF8 (" \xc2\xb7 ");
        juce::String countText;
        if (shownCount != totalCount)
            countText = juce::String (shownCount) + " of " + juce::String (totalCount) + " kits";
        else
            countText = juce::String (shownCount) + (shownCount == 1 ? " kit" : " kits");
        countText += sep + juce::String (numEngines) + (numEngines == 1 ? " engine" : " engines");
        if (! genreIds.empty())
            countText += sep + juce::String (static_cast<int> (genreIds.size())) + " genres";

        g.setColour (Palette::textMuted);
        g.setFont (juce::FontOptions (11.5f, juce::Font::bold));
        g.drawText (countText, header.withTrimmedLeft (134).withTrimmedRight (42), juce::Justification::centredLeft);

        // "ENGINE" caption before the engine chips
        g.setColour (Palette::textMuted);
        g.setFont (juce::FontOptions (9.6f, juce::Font::bold));
        g.drawText ("ENGINE", engineBtns[0].getBounds().translated (-54, 0).withWidth (50),
                    juce::Justification::centredRight, false);

        // Column header strip above listBox (match the ListBox viewport content width so ENG/SOURCE align with rows)
        if (! colHeaderBounds.isEmpty())
        {
            const int x0 = colHeaderBounds.getX() + 1;
            const int y0 = colHeaderBounds.getY();
            const int h  = colHeaderBounds.getHeight();
            const int contentW = listBox.getVisibleContentWidth() > 0 ? listBox.getVisibleContentWidth() : colHeaderBounds.getWidth();
            const auto cols = computeColumns (contentW);
            g.setColour (Palette::textMuted);
            g.setFont (juce::FontOptions (9.2f, juce::Font::bold));
            g.drawText ("KIT",       x0 + cols.nameX,   y0, cols.nameW,   h, juce::Justification::centredLeft, false);
            g.drawText ("GENRE",     x0 + cols.genreX,  y0, cols.genreW,  h, juce::Justification::centredLeft, false);
            g.drawText ("CHARACTER", x0 + cols.tagsX,   y0, cols.tagsW,   h, juce::Justification::centredLeft, false);
            g.drawText ("ENG",       x0 + cols.engX,    y0, cols.engW,    h, juce::Justification::centred, false);
            g.drawText ("SOURCE",    x0 + cols.srcX,    y0, cols.srcW,    h, juce::Justification::centred, false);
        }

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

        inner.removeFromTop (8);

        // Search bar + Genre dropdown row
        auto searchRow = inner.removeFromTop (30);
        genreBox.setBounds (searchRow.removeFromRight (188));
        searchRow.removeFromRight (8);
        searchBox.setBounds (searchRow);
        clearSearchBtn.setBounds (searchRow.getRight() - 26, searchRow.getY() + 3, 22, 24);

        inner.removeFromTop (9);

        // Source chips + Engine chips row
        auto srcRow = inner.removeFromTop (24);
        const int srcWidths[4] = { 46, 72, 60, 82 };
        for (int i = 0; i < 4; ++i)
        {
            sourceBtns[static_cast<std::size_t> (i)].setBounds (srcRow.removeFromLeft (srcWidths[i]));
            srcRow.removeFromLeft (5);
        }

        // Engine chips, right-aligned on the same row
        for (int i = engineui::kNumEngineChips - 1; i >= 0; --i)
        {
            engineBtns[static_cast<std::size_t> (i)].setBounds (srcRow.removeFromRight (i == 0 ? 40 : 45));
            srcRow.removeFromRight (4);
        }

        inner.removeFromTop (7);

        // Column header strip
        colHeaderBounds = inner.removeFromTop (16);
        inner.removeFromTop (2);

        // Footer row
        auto footer = inner.removeFromBottom (32);
        inner.removeFromBottom (14);

        saveAsBtn.setBounds (footer.removeFromLeft (114));
        footer.removeFromLeft (6);
        deleteBtn.setBounds (footer.removeFromLeft (66));
        footer.removeFromLeft (6);
        openKitsBtn.setBounds (footer.removeFromLeft (112));

        loadBtn.setBounds (footer.removeFromRight (82));
        footer.removeFromRight (8);
        cancelBtn.setBounds (footer.removeFromRight (78));

        // Preset list fills remaining center
        listBox.setBounds (inner);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (! getCardBounds().contains (e.getPosition()))
            cancelOverlay();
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
        bool isDraft = false;
        int factoryIndex = -1;
        juce::String name;
        std::string genreId;
        juce::String genreName;
        juce::String tags;
        juce::File file;
        std::string key;
        std::string engineTag; // "club", "warm", "pcm", "snap", "reza", "MIX"; empty when unreadable
    };

    struct ColumnLayout
    {
        int nameX, nameW;
        int genreX, genreW;
        int tagsX, tagsW;
        int engX, engW;
        int srcX, srcW;
    };

    static ColumnLayout computeColumns (int totalWidth) noexcept
    {
        ColumnLayout c {};
        c.srcW = 58;
        c.engW = 42;
        const int rightPad = 12;
        c.srcX = totalWidth - rightPad - c.srcW;
        c.engX = c.srcX - 6 - c.engW;
        c.nameX = 40;
        c.nameW = 196;
        c.genreX = c.nameX + c.nameW + 8;
        c.genreW = 124;
        c.tagsX = c.genreX + c.genreW + 8;
        c.tagsW = std::max (60, c.engX - 10 - c.tagsX);
        return c;
    }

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
        return getLocalBounds().withSizeKeepingCentre (788, 520);
    }

    bool handleNavigationKey (const juce::KeyPress& key)
    {
        if (key == juce::KeyPress::escapeKey)
        {
            cancelOverlay();
            return true;
        }
        if (key == juce::KeyPress::returnKey)
        {
            commitHighlighted();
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
            updateActionButtonStates();
            previewRow (row);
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
            if (sourceFilter == SourceFilter::Yours && e.isFactory)
                continue;
            if (sourceFilter == SourceFilter::Favorites && ! isFav)
                continue;
            if (! genreFilter.empty() && e.genreId != genreFilter)
                continue;
            if (! engineui::engineChipMatches (engineFilter, e.engineTag.c_str()))
                continue;

            if (query.isNotEmpty())
            {
                const juce::String searchable = (e.name + " " + e.genreName + " " + e.tags + " " + e.engineTag
                                                 + (e.isDraft ? " draft" : "")
                                                 + (e.isFactory ? " factory" : " yours user")).toLowerCase();
                if (! searchable.contains (query))
                    continue;
            }

            filteredIndices.push_back (i);
        }

        listBox.updateContent();

        // Highlight active kit if visible, otherwise row 0 (without triggering audition)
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

        updateActionButtonStates();
        repaint();
    }

    void updateActionButtonStates()
    {
        const int row = listBox.getSelectedRow();
        const bool hasSel = (row >= 0 && row < static_cast<int> (filteredIndices.size()));
        const bool canDelete = hasSel && ! allEntries[filteredIndices[static_cast<std::size_t> (row)]].isFactory;

        deleteBtn.setEnabled (canDelete);
        deleteBtn.setAlpha (canDelete ? 1.0f : 0.42f);

        loadBtn.setEnabled (hasSel);
        loadBtn.setAlpha (hasSel ? 1.0f : 0.45f);
    }

    void previewRow (int row)
    {
        if (row < 0 || row >= static_cast<int> (filteredIndices.size()))
            return;

        const auto& e = allEntries[filteredIndices[static_cast<std::size_t> (row)]];
        if (e.isFactory)
        {
            if (callbacks.onPreviewFactoryKit)
                callbacks.onPreviewFactoryKit (e.factoryIndex);
        }
        else
        {
            if (callbacks.onPreviewUserKit)
                callbacks.onPreviewUserKit (e.file, e.name);
        }
        listBox.repaint();
    }

    void commitRow (int row)
    {
        if (row < 0 || row >= static_cast<int> (filteredIndices.size()))
        {
            cancelOverlay();
            return;
        }

        const auto& e = allEntries[filteredIndices[static_cast<std::size_t> (row)]];
        if (e.isFactory)
        {
            if (callbacks.onCommitFactoryKit)
                callbacks.onCommitFactoryKit (e.factoryIndex);
        }
        else
        {
            if (callbacks.onCommitUserKit)
                callbacks.onCommitUserKit (e.file, e.name);
        }
    }

    void commitHighlighted()
    {
        commitRow (listBox.getSelectedRow());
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

    void cancelOverlay()
    {
        if (callbacks.onCancel)
            callbacks.onCancel();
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
        const juce::String emDash = juce::String::charToString (0x2014);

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

        const auto cols = computeColumns (width);

        // 1. Star favorite icon (x: 10..34)
        drawStar (g, juce::Point<float> (22.0f, static_cast<float> (height) * 0.5f), 6.0f, isFav);

        // 2. Kit Name + optional DRAFT badge
        {
            const juce::Font nameFont (juce::FontOptions (12.6f, juce::Font::bold));
            const int draftW = e.isDraft ? 44 : 0;
            const int availNameW = cols.nameW - draftW;
            const int measuredW = static_cast<int> (std::ceil (juce::GlyphArrangement::getStringWidth (nameFont, e.name)));
            const int drawnNameW = std::min (availNameW, measuredW + 2);

            g.setColour (isActive ? Palette::accentCoral : Palette::textPrimary);
            g.setFont (nameFont);
            g.drawText (e.name, cols.nameX, 0, availNameW, height, juce::Justification::centredLeft, true);

            if (e.isDraft)
            {
                const juce::Rectangle<float> dr (static_cast<float> (cols.nameX + drawnNameW + 5),
                                                 static_cast<float> (height - 15) * 0.5f,
                                                 36.0f, 15.0f);
                g.setColour (Palette::ledAmber.withAlpha (0.16f));
                g.fillRoundedRectangle (dr, 3.5f);
                g.setColour (Palette::ledAmber.withAlpha (0.75f));
                g.drawRoundedRectangle (dr, 3.5f, 0.85f);
                g.setColour (Palette::ledAmber);
                g.setFont (juce::FontOptions (8.2f, juce::Font::bold));
                g.drawText ("DRAFT", dr.toNearestInt(), juce::Justification::centred, false);
            }
        }

        // 3. Genre column (em-dash when empty)
        g.setColour (e.genreName.isNotEmpty() ? Palette::textSecondary : Palette::textMuted);
        g.setFont (juce::FontOptions (11.2f));
        g.drawText (e.genreName.isNotEmpty() ? e.genreName : emDash,
                    cols.genreX, 0, cols.genreW, height, juce::Justification::centredLeft, true);

        // 4. Character / tags column (em-dash when empty)
        g.setColour (Palette::textMuted);
        g.setFont (juce::FontOptions (10.8f));
        g.drawText (e.tags.isNotEmpty() ? e.tags : emDash,
                    cols.tagsX, 0, cols.tagsW, height, juce::Justification::centredLeft, true);

        // 5. Engine badge (CLUB / WARM / PCM / SNAP / REZA / MIX)
        if (! e.engineTag.empty())
        {
            const auto eCol = engineTagColour (e.engineTag);
            const juce::Rectangle<float> engRect (static_cast<float> (cols.engX),
                                                  static_cast<float> (height - 18) * 0.5f,
                                                  static_cast<float> (cols.engW), 18.0f);
            g.setColour (eCol.withAlpha (0.16f));
            g.fillRoundedRectangle (engRect, 4.0f);
            g.setColour (eCol.withAlpha (0.80f));
            g.drawRoundedRectangle (engRect, 4.0f, 0.9f);
            g.setColour (eCol);
            g.setFont (juce::FontOptions (9.8f, juce::Font::bold));
            g.drawText (juce::String (e.engineTag).toUpperCase(), engRect.toNearestInt(), juce::Justification::centred);
        }

        // 6. Source badge (FACTORY / YOURS — aligned with Trado & Casal)
        const juce::Rectangle<float> origRect (static_cast<float> (cols.srcX),
                                               static_cast<float> (height - 18) * 0.5f,
                                               static_cast<float> (cols.srcW), 18.0f);
        g.setColour (e.isFactory ? Palette::bgDeep : Palette::ledGreen.withAlpha (0.20f));
        g.fillRoundedRectangle (origRect, 4.0f);
        g.setColour (e.isFactory ? Palette::borderBright : Palette::ledGreen);
        g.drawRoundedRectangle (origRect, 4.0f, 0.85f);
        g.setColour (e.isFactory ? Palette::textMuted : Palette::ledGreen);
        g.setFont (juce::FontOptions (9.2f, juce::Font::bold));
        g.drawText (e.isFactory ? "FACTORY" : "YOURS", origRect.toNearestInt(), juce::Justification::centred);
    }

    void listBoxItemClicked (int row, const juce::MouseEvent& e) override
    {
        if (e.x < 38)
        {
            toggleFavoriteForRow (row);
            return;
        }
        listBox.selectRow (row);
        updateActionButtonStates();
        previewRow (row);
    }

    void listBoxItemDoubleClicked (int row, const juce::MouseEvent& e) override
    {
        if (e.x < 38)
            return;
        listBox.selectRow (row);
        commitRow (row);
    }

    void selectedRowsChanged (int) override
    {
        updateActionButtonStates();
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
            g.setColour (Palette::textMuted.withAlpha (0.85f));
            g.strokePath (star, juce::PathStrokeType (1.1f));
        }
    }

    Callbacks callbacks;
    SourceFilter sourceFilter = SourceFilter::All;
    int engineFilter = engineui::kEngineChipAll;
    std::string genreFilter;
    std::vector<std::string> genreIds;
    juce::String openingKitName;

    std::vector<Entry> allEntries;
    std::vector<std::size_t> filteredIndices;
    std::set<std::string> favoriteKeys;

    SearchTextEditor searchBox;
    juce::TextButton clearSearchBtn;
    juce::ComboBox genreBox;
    juce::TextButton closeBtn;
    std::array<juce::TextButton, 4> sourceBtns;
    std::array<juce::TextButton, engineui::kNumEngineChips> engineBtns;
    juce::Rectangle<int> colHeaderBounds;
    juce::ListBox listBox;

    juce::TextButton saveAsBtn;
    juce::TextButton deleteBtn;
    juce::TextButton openKitsBtn;
    juce::TextButton cancelBtn;
    juce::TextButton loadBtn;

    struct SearchNavBinder
    {
        SearchNavBinder (SearchTextEditor& box, PresetBrowserOverlay& owner)
        {
            box.onNavKey = [&owner] (const juce::KeyPress& k) { return owner.keyPressedFromChild (k); };
        }
    } navBinder { searchBox, *this };
};

} // namespace reza::ui
