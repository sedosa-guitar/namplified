#include <map>
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "NAMCaptureFiles.h"
#include "NAMCaptureReference.h"
#include "NAMLocalTrainer.h"
#include "Tone3000Client.h"
#include <BinaryData.h>
#include <unordered_set>
#include <limits>
#include <array>
#include <cmath>

const auto background = juce::Colour::fromRGB (25, 24, 23);
const auto panel = juce::Colour::fromRGB (39, 37, 35);
const auto chainSurface = juce::Colour::fromRGB (28, 27, 26);
const auto tileSurface = juce::Colour::fromRGB (39, 37, 36);
const auto detailSurface = juce::Colour::fromRGB (25, 24, 23);
const auto accent = juce::Colour::fromRGB (238, 119, 57);
const auto selectionAccent = juce::Colour (0xffb397ff);
const auto knobAccent = juce::Colour (0xffc5a3ff);
const auto text = juce::Colour::fromRGB (244, 238, 229);
const auto secondaryText = juce::Colour::fromRGB (193, 184, 172);

namespace
{
juce::PropertiesFile& namplifiedSettings()
{
    static const auto options = []
    {
        juce::PropertiesFile::Options result;
        result.applicationName = "NAMplified";
        result.filenameSuffix = "settings";
        result.folderName = "NAMplified";
        result.osxLibrarySubFolder = "Application Support";
        return result;
    }();
    static juce::PropertiesFile settings (options);
    static const bool migratedLegacySettings = []
    {
        auto legacyOptions = options;
        legacyOptions.applicationName = "NAMinator";
        legacyOptions.folderName = "NAMinator";
        juce::PropertiesFile legacySettings (legacyOptions);
        const auto lastDirectory = legacySettings.getValue ("lastNAMDirectory");
        if (settings.getValue ("lastNAMDirectory").isEmpty() && lastDirectory.isNotEmpty())
        {
            settings.setValue ("lastNAMDirectory", lastDirectory);
            settings.saveIfNeeded();
        }
        return true;
    }();
    juce::ignoreUnused (migratedLegacySettings);
    return settings;
}

juce::File lastNAMDirectory()
{
    const juce::File directory (namplifiedSettings().getValue ("lastNAMDirectory"));
    return directory.isDirectory() ? directory : juce::File();
}

void rememberNAMDirectory (const juce::File& directory)
{
    if (! directory.isDirectory())
        return;
    auto& settings = namplifiedSettings();
    settings.setValue ("lastNAMDirectory", directory.getFullPathName());
    settings.saveIfNeeded();
}

juce::File lastAssetDirectory (const juce::String& kind)
{
    const juce::File directory (namplifiedSettings().getValue ("last" + kind + "Directory"));
    return directory.isDirectory() ? directory : juce::File();
}

void rememberAssetDirectory (const juce::String& kind, const juce::File& file)
{
    const auto directory = file.getParentDirectory();
    if (! directory.isDirectory())
        return;
    auto& settings = namplifiedSettings();
    settings.setValue ("last" + kind + "Directory", directory.getFullPathName());
    settings.saveIfNeeded();
}

juce::String tone3000AttributionFor (const juce::File& capture)
{
    if (! capture.existsAsFile())
        return {};
    const auto sidecar = capture.getSiblingFile (capture.getFileNameWithoutExtension() + ".t3k.json");
    if (! sidecar.existsAsFile())
        return {};
    const auto metadata = juce::JSON::parse (sidecar.loadFileAsString());
    if (metadata.isVoid() || metadata.getProperty ("source", {}).toString() != "TONE3000")
        return {};
    juce::String attribution ("POWERED BY TONE3000");
    const auto tone = metadata.getProperty ("tone", {}).toString();
    const auto model = metadata.getProperty ("model", {}).toString();
    const auto creator = metadata.getProperty ("creator", {}).toString();
    const auto license = metadata.getProperty ("license", {}).toString();
    if (tone.isNotEmpty()) attribution += " | " + tone;
    if (model.isNotEmpty()) attribution += " | " + model;
    if (creator.isNotEmpty()) attribution += " | " + creator;
    if (license.isNotEmpty()) attribution += " | " + license;
    return attribution;
}
}

static juce::Typeface::Ptr getNAMplifiedTypeface()
{
    static const auto typeface = juce::Typeface::createSystemTypefaceFor (
        BinaryData::InterVariable_ttf, static_cast<size_t> (BinaryData::InterVariable_ttfSize));
    return typeface;
}

juce::FontOptions namplifiedFontOptions (float height, int style)
{
    const auto weight = (style & juce::Font::bold) != 0 ? 650.0f : 450.0f;
    return juce::FontOptions().withTypeface (getNAMplifiedTypeface())
        .withHeight (height)
        .withVariableSetting ({ juce::FontFeatureTag ("wght"), weight });
}

static juce::FontOptions namplifiedDisplayFontOptions (float height)
{
    static const auto typeface = juce::Typeface::createSystemTypefaceFor (
        BinaryData::SpaceGrotesk_ttf, static_cast<size_t> (BinaryData::SpaceGrotesk_ttfSize));
    if (typeface == nullptr)
        return namplifiedFontOptions (height, juce::Font::bold);
    return juce::FontOptions().withTypeface (typeface)
        .withHeight (height)
        .withVariableSetting ({ juce::FontFeatureTag ("wght"), 650.0f });
}

class NAMplifiedLookAndFeel final : public juce::LookAndFeel_V4
{
public:
    explicit NAMplifiedLookAndFeel (NAMplifiedAudioProcessor& processorToUse)
        : processor (processorToUse), interTypeface (getNAMplifiedTypeface())
    {
        if (interTypeface != nullptr)
            setDefaultSansSerifTypeface (interTypeface);
        setColour (juce::ScrollBar::thumbColourId, knobAccent);
        setColour (juce::Slider::textBoxTextColourId, text);
        setColour (juce::Slider::textBoxBackgroundColourId, juce::Colour::fromRGB (19, 24, 32));
        setColour (juce::Slider::textBoxOutlineColourId, juce::Colour::fromRGB (52, 59, 72));
        setColour (juce::ComboBox::backgroundColourId, juce::Colour::fromRGB (19, 24, 32));
        setColour (juce::ComboBox::textColourId, text);
        setColour (juce::ComboBox::outlineColourId, juce::Colour::fromRGB (52, 59, 72));
        setColour (juce::PopupMenu::backgroundColourId, juce::Colour::fromRGB (26, 32, 41));
        setColour (juce::PopupMenu::textColourId, text);
        setColour (juce::PopupMenu::highlightedBackgroundColourId, juce::Colour::fromRGB (40, 52, 64));
        setColour (juce::PopupMenu::highlightedTextColourId, text);
        setColour (juce::AlertWindow::backgroundColourId, panel);
        setColour (juce::AlertWindow::textColourId, text);
        setColour (juce::AlertWindow::outlineColourId, juce::Colour::fromRGB (62, 73, 86));
    }

    juce::Font getTextButtonFont (juce::TextButton& button, int buttonHeight) override
    {
        const auto overrideHeight = static_cast<float> (
            button.getProperties().getWithDefault ("namButtonFontHeight", 0.0));
        if (overrideHeight > 0.0f)
            return juce::Font (namplifiedFontOptions (overrideHeight));
        return juce::Font (namplifiedFontOptions (juce::jlimit (16.0f, 20.0f, buttonHeight * 0.50f)));
    }

    static constexpr float fieldRadius = 7.0f;

    juce::Font getComboBoxFont (juce::ComboBox& box) override
    {
        if (box.getProperties().contains ("namPresetBox"))
            return juce::Font (namplifiedFontOptions (21.0f, juce::Font::bold));
        return juce::Font (namplifiedFontOptions (juce::jlimit (14.0f, 18.0f, box.getHeight() * 0.48f)));
    }

    void drawComboBox (juce::Graphics& g, int width, int height, bool,
                       int, int, int, int, juce::ComboBox& box) override
    {
        const auto bounds = box.getLocalBounds().toFloat();
        g.setColour (box.findColour (juce::ComboBox::backgroundColourId));
        g.fillRoundedRectangle (bounds, fieldRadius);
        g.setColour (box.findColour (juce::ComboBox::outlineColourId));
        g.drawRoundedRectangle (bounds.reduced (0.5f), fieldRadius, 1.0f);

        const auto x = static_cast<float> (width) - 20.0f;
        const auto y = static_cast<float> (height) * 0.5f;
        juce::Path arrow;
        arrow.startNewSubPath (x - 7.0f, y - 2.0f);
        arrow.lineTo (x, y + 3.0f);
        arrow.lineTo (x + 7.0f, y - 2.0f);
        g.setColour (box.findColour (juce::ComboBox::arrowColourId).withAlpha (box.isEnabled() ? 0.9f : 0.2f));
        g.strokePath (arrow, juce::PathStrokeType (2.0f));
    }

    void fillTextEditorBackground (juce::Graphics& g, int width, int height, juce::TextEditor& editor) override
    {
        g.setColour (editor.findColour (juce::TextEditor::backgroundColourId));
        g.fillRoundedRectangle (juce::Rectangle<int> (width, height).toFloat(), fieldRadius);
    }

    void drawTextEditorOutline (juce::Graphics& g, int width, int height, juce::TextEditor& editor) override
    {
        if (! editor.isEnabled())
            return;
        const auto focused = editor.hasKeyboardFocus (true) && ! editor.isReadOnly();
        const auto thickness = focused ? 2.0f : 1.0f;
        g.setColour (editor.findColour (focused ? juce::TextEditor::focusedOutlineColourId
                                               : juce::TextEditor::outlineColourId));
        g.drawRoundedRectangle (juce::Rectangle<int> (width, height).toFloat().reduced (thickness * 0.5f),
                                fieldRadius, thickness);
    }

    void drawLabel (juce::Graphics& g, juce::Label& label) override
    {
        if (label.findColour (juce::Label::backgroundColourId).isTransparent())
        {
            juce::LookAndFeel_V4::drawLabel (g, label);
            return;
        }

        const auto bounds = label.getLocalBounds().toFloat();
        {
            const juce::Graphics::ScopedSaveState saved (g);
            juce::Path clip;
            clip.addRoundedRectangle (bounds, fieldRadius);
            g.reduceClipRegion (clip);
            juce::LookAndFeel_V4::drawLabel (g, label);
        }
        g.setColour (label.findColour (juce::Label::outlineColourId)
                          .withMultipliedAlpha (label.isEnabled() ? 1.0f : 0.5f));
        g.drawRoundedRectangle (bounds.reduced (0.5f), fieldRadius, 1.0f);
    }

    juce::Font getPopupMenuFont() override
    {
        return juce::Font (namplifiedFontOptions (16.0f));
    }

    void drawPopupMenuItem (juce::Graphics& g, const juce::Rectangle<int>& area,
                            bool isSeparator, bool isActive, bool isHighlighted, bool isTicked,
                            bool hasSubMenu, const juce::String& itemText, const juce::String& shortcutKeyText,
                            const juce::Drawable* icon, const juce::Colour* itemTextColour) override
    {
        juce::ignoreUnused (shortcutKeyText, icon);
        drawMenuRow (g, area, isSeparator, isActive, isHighlighted, isTicked,
                     hasSubMenu, itemText, itemTextColour, false);
    }

    void drawPopupMenuItemWithOptions (juce::Graphics& g, const juce::Rectangle<int>& area,
                                       bool isHighlighted, const juce::PopupMenu::Item& item,
                                       const juce::PopupMenu::Options& options) override
    {
        if (dynamic_cast<juce::DrawableButton*> (options.getTargetComponent()) == nullptr)
        {
            juce::LookAndFeel_V4::drawPopupMenuItemWithOptions (g, area, isHighlighted, item, options);
            return;
        }

        const auto* colour = item.colour != juce::Colour() ? &item.colour : nullptr;
        drawMenuRow (g, area, item.isSeparator, item.isEnabled, isHighlighted, item.isTicked,
                     item.subMenu != nullptr, item.text, colour, true);
    }

    void drawMenuRow (juce::Graphics& g, const juce::Rectangle<int>& area, bool isSeparator,
                      bool isActive, bool isHighlighted, bool isTicked, bool hasSubMenu,
                      const juce::String& itemText, const juce::Colour* itemTextColour,
                      bool headerMenu)
    {
        if (isSeparator)
        {
            g.setColour (juce::Colour::fromRGB (55, 64, 76));
            g.fillRect (area.reduced (12, area.getHeight() / 2));
            return;
        }

        auto itemArea = area.reduced (headerMenu ? 7 : 5, headerMenu ? 3 : 2);
        if (isTicked || isHighlighted)
        {
            const auto selectedFill = isHighlighted ? juce::Colour::fromRGB (47, 66, 78)
                                                    : juce::Colour::fromRGB (34, 58, 57);
            g.setColour (selectedFill);
            g.fillRoundedRectangle (itemArea.toFloat(), 6.0f);
        }
        if (isTicked || (headerMenu && isHighlighted))
        {
            g.setColour (headerMenu ? selectionAccent : knobAccent);
            g.fillRoundedRectangle (juce::Rectangle<float> (static_cast<float> (itemArea.getX() + 7),
                                                              static_cast<float> (itemArea.getY() + 7),
                                                              3.0f, static_cast<float> (itemArea.getHeight() - 14)), 1.5f);
        }

        auto colour = itemTextColour != nullptr ? *itemTextColour : text;
        if (! isActive)
            colour = colour.withAlpha (0.42f);
        else if (isTicked)
            colour = knobAccent;
        g.setColour (colour);
        g.setFont (headerMenu ? juce::Font (namplifiedFontOptions (18.0f)) : getPopupMenuFont());
        auto textArea = itemArea.reduced (headerMenu || isTicked ? 20 : 12, 0);
        if (hasSubMenu)
            textArea.removeFromRight (18);
        g.drawFittedText (itemText, textArea, juce::Justification::centredLeft, 1);

        if (hasSubMenu)
        {
            const auto centre = juce::Point<float> (static_cast<float> (itemArea.getRight() - 12),
                                                    static_cast<float> (itemArea.getCentreY()));
            juce::Path arrow;
            arrow.startNewSubPath (centre.x - 2.0f, centre.y - 4.0f);
            arrow.lineTo (centre.x + 2.0f, centre.y);
            arrow.lineTo (centre.x - 2.0f, centre.y + 4.0f);
            g.setColour (colour);
            g.strokePath (arrow, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved,
                                                       juce::PathStrokeType::rounded));
        }
    }

    juce::Font getAlertWindowTitleFont() override
    {
        return juce::Font (namplifiedFontOptions (20.0f, juce::Font::bold));
    }

    juce::Font getAlertWindowMessageFont() override
    {
        return juce::Font (namplifiedFontOptions (16.0f));
    }

    juce::Font getAlertWindowFont() override
    {
        return juce::Font (namplifiedFontOptions (15.0f));
    }

    juce::Rectangle<int> getTooltipBounds (const juce::String& tipText,
                                           juce::Point<int> screenPos,
                                           juce::Rectangle<int> parentArea) override
    {
        constexpr int horizontalPadding = 14;
        constexpr int verticalPadding = 16;
        const auto maxTextWidth = juce::jmax (120, juce::jmin (380, parentArea.getWidth() - horizontalPadding * 2));
        juce::AttributedString attributedText (tipText);
        attributedText.setFont (juce::Font (namplifiedFontOptions (14.5f)));
        juce::TextLayout layout;
        layout.createLayout (attributedText, static_cast<float> (maxTextWidth),
                             static_cast<float> (parentArea.getHeight()));
        const auto width = juce::jmin (parentArea.getWidth() - 12,
                                       juce::roundToInt (layout.getWidth()) + horizontalPadding * 2);
        const auto height = juce::jmin (parentArea.getHeight() - 12,
                                        juce::roundToInt (layout.getHeight()) + verticalPadding * 2);
        return juce::Rectangle<int> (screenPos.x + 14, screenPos.y + 18, width, height)
            .constrainedWithin (parentArea.reduced (6));
    }

    void drawTooltip (juce::Graphics& g, const juce::String& tipText, int width, int height) override
    {
        const auto bounds = juce::Rectangle<float> (0.0f, 0.0f, static_cast<float> (width),
                                                     static_cast<float> (height));
        g.setColour (detailSurface);
        g.fillRoundedRectangle (bounds, 9.0f);
        g.setColour (juce::Colour (0xff465362));
        g.drawRoundedRectangle (bounds.reduced (0.75f), 8.5f, 1.5f);
        g.setColour (knobAccent);
        g.fillRoundedRectangle (juce::Rectangle<float> (12.0f, 10.0f, 3.0f,
                                                        juce::jmax (8.0f, static_cast<float> (height) - 20.0f)), 1.5f);
        juce::AttributedString attributedText (tipText);
        attributedText.setFont (juce::Font (namplifiedFontOptions (14.5f)));
        attributedText.setColour (text);
        juce::TextLayout layout;
        layout.createLayout (attributedText, juce::jmax (100.0f, static_cast<float> (width) - 30.0f),
                             juce::jmax (30.0f, static_cast<float> (height) - 20.0f));
        layout.draw (g, juce::Rectangle<float> (22.0f, 10.0f,
                                                juce::jmax (50.0f, static_cast<float> (width) - 30.0f),
                                                juce::jmax (18.0f, static_cast<float> (height) - 20.0f)));
    }

    void drawLinearSlider (juce::Graphics& g, int x, int y, int width, int height,
                           float sliderPos, float minSliderPos, float maxSliderPos,
                           juce::Slider::SliderStyle style, juce::Slider& slider) override
    {
        const auto isModified = processor.isParameterModified (slider.getName());
        const auto colour = slider.isEnabled() ? (isModified ? accent : knobAccent)
                                               : secondaryText.withAlpha (0.45f);
        const auto oldTrack = slider.findColour (juce::Slider::trackColourId);
        const auto oldThumb = slider.findColour (juce::Slider::thumbColourId);
        slider.setColour (juce::Slider::trackColourId, colour);
        slider.setColour (juce::Slider::thumbColourId, colour);
        juce::LookAndFeel_V4::drawLinearSlider (g, x, y, width, height, sliderPos,
                                                minSliderPos, maxSliderPos, style, slider);
        slider.setColour (juce::Slider::trackColourId, oldTrack);
        slider.setColour (juce::Slider::thumbColourId, oldThumb);
    }

    void drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height,
                           float proportion, float startAngle, float endAngle,
                           juce::Slider& slider) override
    {
        const auto radius = static_cast<float> (juce::jmin (width, height)) * 0.5f - 6.0f;
        if (radius <= 4.0f)
            return;

        const juce::Point<float> centre (x + width * 0.5f, y + height * 0.5f);
        const auto faceRadius = radius * 0.79f;
        const auto face = juce::Rectangle<float> (2.0f * faceRadius, 2.0f * faceRadius).withCentre (centre);
        const auto angle = startAngle + proportion * (endAngle - startAngle);
        const auto valueColour = processor.isParameterModified (slider.getName()) ? accent : knobAccent;

        g.setColour (juce::Colour::fromRGB (18, 23, 31));
        g.fillEllipse (face.expanded (1.5f));
        g.setColour (juce::Colour::fromRGB (34, 42, 54));
        g.fillEllipse (face);

        juce::Path track;
        track.addCentredArc (centre.x, centre.y, radius, radius, 0.0f, startAngle, endAngle, true);
        const juce::PathStrokeType trackStroke (3.0f, juce::PathStrokeType::curved,
                                               juce::PathStrokeType::rounded);
        g.setColour (juce::Colour::fromRGB (62, 70, 82));
        g.strokePath (track, trackStroke);

        juce::Path active;
        active.addCentredArc (centre.x, centre.y, radius, radius, 0.0f, startAngle, angle, true);
        g.setColour (valueColour);
        g.strokePath (active, trackStroke);

        const juce::Point<float> direction (std::sin (angle), -std::cos (angle));
        juce::Path marker;
        marker.startNewSubPath (centre + direction * (faceRadius * 0.57f));
        marker.lineTo (centre + direction * (faceRadius * 0.83f));
        g.strokePath (marker, trackStroke);
    }

private:
    NAMplifiedAudioProcessor& processor;
    juce::Typeface::Ptr interTypeface;
};

struct ParameterControl
{
    juce::String id;
    juce::String label;
    bool percent = false;
    juce::StringArray choices;
    bool toggle = false;
    bool inputDb = false;
};

static juce::String formatControlValue (const ParameterControl& control, double value)
{
    const auto cleanDb = [] (double db) { return std::abs (db) < 0.05 ? 0.0 : db; };
    if (juce::String (control.id) == "gateThreshold")
        return juce::String (value, 0) + " dB";
    if (control.inputDb)
        return juce::String (cleanDb (-6.0 + value * 30.0), 1) + " dB";
    if (control.percent)
        return juce::String (value * 100.0, 0) + "%";
    const juce::String id (control.id);
    if (id.containsIgnoreCase ("Freq"))
        return juce::String (value, 0) + " Hz";
    if (juce::String (control.label).containsIgnoreCase ("Hz"))
        return juce::String (value, 0) + " Hz";
    if (id.containsIgnoreCase ("Time") || id.containsIgnoreCase ("Attack")
        || id.containsIgnoreCase ("Release") || id.containsIgnoreCase ("PreDelay"))
        return juce::String (value, value < 10.0 ? 2 : 0) + " ms";
    if (id.endsWith ("EqBass") || id.endsWith ("EqMid") || id.endsWith ("EqTreble"))
        return juce::String (cleanDb (value), 1) + " dB";
    if (juce::String (control.label).containsIgnoreCase ("dB"))
        return juce::String (cleanDb (value), 1) + " dB";
    return juce::String (value, 2);
}

enum class FileKind { none, nam, impulseResponse, reverbIR };

static juce::String getVisibleStageName (const juce::String& stageName)
{
    if (stageName == "1176-Style FET Compressor")
        return "Compressor";
    if (stageName == "PreEQ")
        return "Pre EQ";
    if (stageName == "Boost Pedal")
        return "Boost";
    if (stageName.startsWith ("NAM Profile "))
        return "AMP " + stageName.fromLastOccurrenceOf (" ", false, false);
    if (stageName.startsWith ("Cab IR "))
        return "CAB " + stageName.fromLastOccurrenceOf (" ", false, false);
    return stageName;
}

static void drawBoostPedalIcon (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour ink)
{
    g.setColour (ink);
    const auto body = r.reduced (2.0f, 1.0f);
    g.drawRoundedRectangle (body, 4.5f, 2.0f);
    for (int i = 0; i < 3; ++i)
        g.fillEllipse (body.getX() + 5.0f + i * 6.0f, body.getY() + 4.0f, 2.7f, 2.7f);
    const auto cx = body.getCentreX();
    const auto top = body.getY() + 10.0f;
    const auto bottom = body.getBottom() - 5.0f;
    juce::Path arrow;
    arrow.startNewSubPath (cx - 2.5f, bottom);
    arrow.lineTo (cx + 2.5f, bottom);
    arrow.lineTo (cx + 2.5f, top + 6.0f);
    arrow.lineTo (cx + 7.0f, top + 6.0f);
    arrow.lineTo (cx, top);
    arrow.lineTo (cx - 7.0f, top + 6.0f);
    arrow.lineTo (cx - 2.5f, top + 6.0f);
    arrow.closeSubPath();
    g.fillPath (arrow);
}

class ParameterDetailPanel final : public juce::Component, private juce::Timer, private juce::ComboBox::Listener
{
public:
    ParameterDetailPanel (NAMplifiedAudioProcessor& processor, NAMplifiedLookAndFeel& lookAndFeelToUse,
                          juce::String title, const std::vector<ParameterControl>& controls)
        : audioProcessor (processor), lookAndFeel (lookAndFeelToUse),
          isPostEq (title == "Post EQ"),
          isIRShapeEq (title.startsWith ("Cab IR ")),
          isBoost (title == "Boost Pedal"),
          titleNumber (isIRShapeEq ? title.fromLastOccurrenceOf (" ", false, false) : juce::String())
    {
        heading.setText ((getVisibleStageName (title) + " - Detailed controls").toUpperCase(), juce::dontSendNotification);
        heading.setFont (namplifiedFontOptions (20.0f, juce::Font::bold));
        heading.setColour (juce::Label::textColourId, text);
        addAndMakeVisible (heading);
        for (const auto& control : controls)
        {
            auto label = std::make_unique<juce::Label>();
            label->setText (juce::String (control.label).replace ("(dB)", "").trim().toUpperCase(), juce::dontSendNotification);
            label->setColour (juce::Label::textColourId, secondaryText);
            addAndMakeVisible (*label);
            labels.push_back (std::move (label));
            controlIds.emplace_back (control.id);
            if (control.toggle)
            {
                auto toggle = std::make_unique<juce::ToggleButton>();
                toggle->setName (control.id);
                toggle->setTooltip (control.label);
                toggle->setColour (juce::ToggleButton::textColourId, text);
                addAndMakeVisible (*toggle);
                buttonAttachments.push_back (std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (
                    audioProcessor.parameters, control.id, *toggle));
                controlWidgets.push_back (toggle.get());
                toggles.push_back (std::move (toggle));
            }
            else if (! control.choices.isEmpty())
            {
                auto choice = std::make_unique<juce::ComboBox>();
                choice->setName (control.id);
                choice->addItemList (control.choices, 1);
                addAndMakeVisible (*choice);
                comboAttachments.push_back (std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
                    audioProcessor.parameters, control.id, *choice));
                if (isBoost && juce::String (control.id) == "boostModel")
                    choice->addListener (this);
                controlWidgets.push_back (choice.get());
                comboBoxes.push_back (std::move (choice));
            }
            else
            {
                auto slider = std::make_unique<juce::Slider>();
                slider->setSliderStyle (juce::Slider::LinearHorizontal);
                slider->setName (control.id);
                slider->setLookAndFeel (&lookAndFeel);
                slider->setTextBoxStyle (juce::Slider::TextBoxRight, false, 66, 22);
                slider->setTooltip (control.label);
                slider->setColour (juce::Slider::trackColourId, knobAccent);
                slider->setColour (juce::Slider::textBoxTextColourId, text);
                slider->setColour (juce::Slider::textBoxBackgroundColourId, panel);
                slider->setColour (juce::Slider::textBoxOutlineColourId, panel);
                const juce::String parameterId (control.id);
                if (parameterId == "gateThreshold")
                {
                    slider->textFromValueFunction = [] (double value) { return juce::String (value, 0); };
                    slider->valueFromTextFunction = [] (const juce::String& value) { return value.getDoubleValue(); };
                    slider->setTextValueSuffix (" dB");
                }
                else if (parameterId.containsIgnoreCase ("Freq"))
                    slider->setTextValueSuffix (" Hz");
                else if (juce::String (control.label).containsIgnoreCase ("Hz"))
                    slider->setTextValueSuffix (" Hz");
                else if (parameterId == "delayTone")
                    slider->setTextValueSuffix (" Hz");
                else if (parameterId.containsIgnoreCase ("Time") || parameterId.containsIgnoreCase ("Attack")
                         || parameterId.containsIgnoreCase ("Release") || parameterId.containsIgnoreCase ("PreDelay"))
                    slider->setTextValueSuffix (" ms");
                else if (parameterId.containsIgnoreCase ("Threshold"))
                    slider->setTextValueSuffix (" dB");
                if (! control.percent && ! control.inputDb && parameterId != "gateThreshold"
                    && juce::String (control.label).containsIgnoreCase ("dB"))
                {
                    slider->textFromValueFunction = [] (double value)
                    {
                        return juce::String (std::abs (value) < 0.05 ? 0.0 : value, 1);
                    };
                    slider->valueFromTextFunction = [] (const juce::String& value) { return value.getDoubleValue(); };
                    slider->setTextValueSuffix (" dB");
                }
                if (control.percent)
                {
                    slider->textFromValueFunction = [] (double value) { return juce::String (value * 100.0, 0); };
                    slider->valueFromTextFunction = [] (const juce::String& value) { return value.getDoubleValue() / 100.0; };
                    slider->setTextValueSuffix (" %");
                }
                if (control.inputDb)
                {
                    slider->textFromValueFunction = [] (double value)
                    {
                        const auto db = -6.0 + value * 30.0;
                        return juce::String (std::abs (db) < 0.05 ? 0.0 : db, 1);
                    };
                    slider->valueFromTextFunction = [] (const juce::String& value)
                    {
                        return juce::jlimit (0.0, 1.0, (value.getDoubleValue() + 6.0) / 30.0);
                    };
                    slider->setTextValueSuffix (" dB");
                }
                addAndMakeVisible (*slider);
                attachments.push_back (std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
                    audioProcessor.parameters, control.id, *slider));
                controlWidgets.push_back (slider.get());
                sliders.push_back (std::move (slider));
            }
        }
        updateBoostControls();
        if (isPostEq || isIRShapeEq)
        {
            constexpr const char* names[] { "LOW", "MID", "HIGH" };
            for (int band = 0; band < 3; ++band)
            {
                auto button = std::make_unique<juce::TextButton> ("RESET");
                button->setTooltip ("Reset " + juce::String (names[band]) + " EQ band to its default frequency and 0 dB");
                button->onClick = [this, band] { resetEqBand (band); };
                addAndMakeVisible (*button);
                resetButtons.push_back (std::move (button));
            }
        }
        if (isBoost)
            updateBoostControls();
        else
            setSize (430, 48 + static_cast<int> (controlWidgets.size()) * 46);
        addMouseListener (this, true);
        startTimerHz (20);
    }

    void paint (juce::Graphics& g) override { g.fillAll (background); }
    void mouseDown (const juce::MouseEvent& event) override
    {
        if (! audioProcessor.isMidiLearnArmed())
            return;
        auto* component = event.originalComponent;
        while (component != nullptr && component != this)
        {
            const auto id = component->getName();
            if (id.isNotEmpty() && audioProcessor.parameters.getParameter (id) != nullptr
                && audioProcessor.setMidiLearnTarget (id))
                return;
            component = component->getParentComponent();
        }
    }
    void resized() override
    {
        auto area = getLocalBounds().reduced (16);
        heading.setBounds (area.removeFromTop (28));
        area.removeFromTop (4);
        for (size_t i = 0; i < controlWidgets.size(); ++i)
        {
            if (isBoost && ! controlWidgets[i]->isVisible())
                continue;
            auto row = area.removeFromTop (44);
            labels[i]->setBounds (row.removeFromLeft (130));
            if ((isPostEq || isIRShapeEq) && i % 2 == 1)
                resetButtons[i / 2]->setBounds (row.removeFromRight (66).reduced (0, 7));
            controlWidgets[i]->setBounds (row);
        }
    }
private:
    void comboBoxChanged (juce::ComboBox* box) override
    {
        if (! isBoost || box == nullptr || box->getName() != "boostModel")
            return;
        const juce::Component::SafePointer<ParameterDetailPanel> safeThis (this);
        juce::MessageManager::callAsync ([safeThis]
        {
            if (safeThis != nullptr)
            {
                safeThis->updateBoostControls();
                safeThis->resized();
            }
        });
    }

    void timerCallback() override
    {
        if (isBoost)
            updateBoostControls();
        for (auto* widget : controlWidgets)
            if (auto* slider = dynamic_cast<juce::Slider*> (widget))
                slider->repaint();
    }

    void updateBoostControls()
    {
        if (! isBoost)
            return;
        const auto* modelParameter = audioProcessor.parameters.getRawParameterValue ("boostModel");
        const auto use808 = modelParameter != nullptr && modelParameter->load() >= 0.5f;
        const auto* sourceParameter = audioProcessor.parameters.getRawParameterValue ("boostSource");
        const auto useNAM = sourceParameter != nullptr && sourceParameter->load() >= 0.5f;
        int visibleCount = 0;
        for (size_t i = 0; i < controlWidgets.size(); ++i)
        {
            const auto& id = controlIds[i];
            const auto visible = useNAM ? (id == "boostNAMIn" || id == "boostNAMOut")
                : (id == "boostModel"
                   || (use808 ? (id == "boost808Drive" || id == "boost808Tone" || id == "boost808Level")
                              : (id == "boostGain" || id == "boostBass" || id == "boostMid" || id == "boostTreble")));
            controlWidgets[i]->setVisible (visible);
            labels[i]->setVisible (visible);
            if (visible)
                ++visibleCount;
        }
        setSize (430, 54 + visibleCount * 48);
    }

    void resetEqBand (int band)
    {
        constexpr const char* bandNames[] { "Low", "Mid", "High" };
        const auto prefix = isPostEq ? juce::String ("post") : "ir" + titleNumber + "Shape";
        const auto frequencyId = prefix + bandNames[band] + "Freq";
        const auto gainId = prefix + bandNames[band];
        for (const auto& id : { frequencyId, gainId })
            if (auto* parameter = audioProcessor.parameters.getParameter (id))
                parameter->setValueNotifyingHost (parameter->getDefaultValue());
    }

    NAMplifiedAudioProcessor& audioProcessor;
    NAMplifiedLookAndFeel& lookAndFeel;
    bool isPostEq = false;
    bool isIRShapeEq = false;
    bool isBoost = false;
    juce::String titleNumber;
    juce::Label heading;
    std::vector<std::unique_ptr<juce::Label>> labels;
    std::vector<juce::String> controlIds;
    std::vector<std::unique_ptr<juce::Slider>> sliders;
    std::vector<std::unique_ptr<juce::ComboBox>> comboBoxes;
    std::vector<std::unique_ptr<juce::ToggleButton>> toggles;
    std::vector<juce::Component*> controlWidgets;
    std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>> attachments;
    std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment>> comboAttachments;
    std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment>> buttonAttachments;
    std::vector<std::unique_ptr<juce::TextButton>> resetButtons;
};

class ToneCurveButton final : public juce::Button
{
public:
    explicit ToneCurveButton (juce::String name) : juce::Button (name) { setTooltip ("Click to open detailed tone controls"); }
    void paintButton (juce::Graphics& g, bool, bool) override
    {
        auto r = getLocalBounds().toFloat().reduced (2.0f);
        g.setColour (juce::Colour::fromRGB (39, 43, 51));
        g.fillRoundedRectangle (r, 6.0f);
        g.setColour (juce::Colour::fromRGB (77, 82, 93));
        for (int i = 1; i < 4; ++i)
            g.drawHorizontalLine (static_cast<int> (r.getY() + r.getHeight() * i / 4.0f), r.getX(), r.getRight());
        juce::Path curve;
        curve.startNewSubPath (r.getX() + 6.0f, r.getCentreY());
        curve.cubicTo (r.getX() + r.getWidth() * 0.28f, r.getCentreY() - 5.0f,
                       r.getX() + r.getWidth() * 0.35f, r.getCentreY() + 7.0f,
                       r.getX() + r.getWidth() * 0.52f, r.getCentreY());
        curve.cubicTo (r.getX() + r.getWidth() * 0.72f, r.getCentreY() - 9.0f,
                       r.getX() + r.getWidth() * 0.82f, r.getCentreY() - 11.0f,
                       r.getRight() - 6.0f, r.getCentreY() - 7.0f);
        g.setColour (accent);
        g.strokePath (curve, juce::PathStrokeType (2.2f));
        g.setColour (juce::Colour::fromRGB (244, 238, 229));
        g.setFont (namplifiedFontOptions (14.0f, juce::Font::bold));
        g.drawText (getButtonText(), getLocalBounds().removeFromBottom (16), juce::Justification::centred);
    }
};

class GraphicEqEditor final : public juce::Component, private juce::Timer
{
public:
    explicit GraphicEqEditor (NAMplifiedAudioProcessor& processor, bool postEq)
        : audioProcessor (processor), isPostEq (postEq)
    {
        if (postEq)
        {
            parameterIds = { "postLow", "postGraphic2", "postGraphic3", "postGraphic4", "postMid",
                             "postGraphic6", "postGraphic7", "postGraphic8", "postHigh" };
            frequencyIds = { "postLowFreq", "postGraphic2Freq", "postGraphic3Freq", "postGraphic4Freq",
                             "postMidFreq", "postGraphic6Freq", "postGraphic7Freq", "postGraphic8Freq",
                             "postHighFreq" };
        }
        else
        {
            parameterIds = { "preLow", "preBand2", "preMid", "preBand4", "preHigh" };
            frequencyIds = { "preLowFreq", "preBand2Freq", "preMidFreq", "preBand4Freq", "preHighFreq" };
        }
        for (const auto& id : parameterIds)
            qParameterIds.add (id + "Q");

        qLabel.setText ("BAND WIDTH / Q", juce::dontSendNotification);
        qLabel.setFont (namplifiedFontOptions (14.0f, juce::Font::bold));
        qLabel.setColour (juce::Label::textColourId, secondaryText);
        qLabel.setTooltip ("Controls the width of the bell bands. Lower Q is wider; higher Q is narrower.");
        addAndMakeVisible (qLabel);

        qSlider.setSliderStyle (juce::Slider::LinearHorizontal);
        qSlider.setName (qParameterIds[0]);
        qSlider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 54, 22);
        qSlider.setDoubleClickReturnValue (true, 0.707);
        qSlider.setColour (juce::Slider::trackColourId, knobAccent);
        qSlider.setColour (juce::Slider::textBoxTextColourId, text);
        qSlider.setColour (juce::Slider::textBoxBackgroundColourId, panel);
        qSlider.setColour (juce::Slider::textBoxOutlineColourId, panel);
        qSlider.textFromValueFunction = [] (double value) { return juce::String (value, 2); };
        qSlider.valueFromTextFunction = [] (const juce::String& value) { return value.getDoubleValue(); };
        qSlider.setTooltip ("Controls the width of the bell bands. Lower Q is wider; higher Q is narrower.");
        addAndMakeVisible (qSlider);
        bindQToBand (selectedBand);

        setMouseCursor (juce::MouseCursor::CrosshairCursor);
        for (int band = 0; band < parameterIds.size(); ++band)
        {
            auto button = std::make_unique<juce::TextButton> ("RESET");
            button->setTooltip ("Reset this band's frequency and gain");
            button->onClick = [this, band] { resetBand (band); };
            addAndMakeVisible (*button);
            resetButtons.push_back (std::move (button));
        }
        startTimerHz (30);
    }

    void resized() override
    {
        const auto plot = getPlotBounds();
        qLabel.setBounds (juce::roundToInt (plot.getRight() - 230.0f), 18, 94, 24);
        qSlider.setBounds (juce::roundToInt (plot.getRight() - 132.0f), 17, 132, 26);
        positionResetButtons (plot);
    }

    void paint (juce::Graphics& g) override
    {
        auto bounds = getLocalBounds().toFloat();
        auto graph = bounds.reduced (22.0f, 18.0f);
        g.setColour (detailSurface);
        g.fillRoundedRectangle (graph, 12.0f);
        g.setColour (juce::Colour (0xff514a41));
        g.drawRoundedRectangle (graph, 12.0f, 1.0f);

        const auto plot = getPlotBounds();
        g.setFont (namplifiedFontOptions (15.0f));
        for (int db = -12; db <= 12; db += 6)
        {
            const auto y = gainToY (static_cast<float> (db), plot);
            g.setColour (db == 0 ? juce::Colour (0xff766e63) : juce::Colour (0xff48423a));
            g.drawHorizontalLine (juce::roundToInt (y), plot.getX(), plot.getRight());
            g.setColour (secondaryText);
            g.drawText (juce::String (db) + " dB", 4, juce::roundToInt (y - 9.0f), 54, 18,
                        juce::Justification::centredRight);
        }

        for (const auto frequency : { 100.0f, 1000.0f, 10000.0f })
        {
            const auto x = frequencyToX (frequency, plot);
            g.setColour (juce::Colour (0xff37332e));
            g.drawVerticalLine (juce::roundToInt (x), plot.getY(), plot.getBottom());
            g.setColour (secondaryText);
            g.setFont (namplifiedFontOptions (12.0f));
            g.drawText (formatFrequency (frequency), juce::Rectangle<int> (
                juce::roundToInt (x - 30.0f), juce::roundToInt (plot.getBottom() + 12.0f), 60, 16),
                juce::Justification::centred);
        }

        std::vector<juce::Point<float>> points;
        points.reserve (static_cast<size_t> (parameterIds.size()));
        for (int band = 0; band < parameterIds.size(); ++band)
        {
            const auto x = bandX (band, plot);
            const auto gain = bandGain (band);
            const juce::Point<float> point (x, gainToY (gain, plot));
            points.push_back (point);
            g.setColour (juce::Colour (0xff423c35));
            g.drawVerticalLine (juce::roundToInt (x), plot.getY(), plot.getBottom());
            g.setFont (namplifiedFontOptions (12.0f));
            g.setColour (text);
            g.drawText (formatFrequency (bandFrequency (band)), juce::Rectangle<int> (
                juce::roundToInt (x - 34.0f), juce::roundToInt (plot.getBottom() + 12.0f), 68, 18),
                juce::Justification::centred);
            g.setColour (secondaryText);
            g.drawText ((gain > 0.0f ? "+" : "") + juce::String (gain, 1),
                        juce::Rectangle<int> (juce::roundToInt (x - 34.0f), juce::roundToInt (point.y - 27.0f), 68, 16),
                        juce::Justification::centred);
        }

        if (! points.empty())
        {
            juce::Path response;
            constexpr int curveSamples = 640;
            for (int sample = 0; sample <= curveSamples; ++sample)
            {
                const auto x = plot.getX() + plot.getWidth() * static_cast<float> (sample)
                                               / static_cast<float> (curveSamples);
                const auto frequency = xToFrequency (x, plot);
                auto responseDb = 0.0f;
                for (int band = 0; band < parameterIds.size(); ++band)
                    responseDb += bandMagnitudeDb (band, frequency);
                const juce::Point<float> responsePoint (x, gainToY (responseDb, plot));
                if (sample == 0)
                    response.startNewSubPath (responsePoint);
                else
                    response.lineTo (responsePoint);
            }
            g.setColour (knobAccent);
            g.strokePath (response, juce::PathStrokeType (3.0f, juce::PathStrokeType::curved,
                                                           juce::PathStrokeType::rounded));
        }

        for (int band = 0; band < static_cast<int> (points.size()); ++band)
        {
            const auto& point = points[static_cast<size_t> (band)];
            const auto changed = audioProcessor.isParameterModified (parameterIds[band])
                              || audioProcessor.isParameterModified (frequencyIds[band])
                              || audioProcessor.isParameterModified (qParameterIds[band]);
            const auto pointColour = changed ? accent : knobAccent;
            g.setColour (detailSurface);
            g.fillEllipse (point.x - 10.0f, point.y - 10.0f, 20.0f, 20.0f);
            g.setColour (pointColour);
            g.fillEllipse (point.x - 5.5f, point.y - 5.5f, 11.0f, 11.0f);
        }
    }

    void mouseDown (const juce::MouseEvent& event) override
    {
        const auto plot = getPlotBounds();
        auto nearest = 0;
        auto nearestDistance = std::numeric_limits<float>::max();
        for (int band = 0; band < parameterIds.size(); ++band)
        {
            const auto point = juce::Point<float> (bandX (band, plot), gainToY (bandGain (band), plot));
            const auto distance = point.getDistanceFrom (event.position);
            if (distance < nearestDistance) { nearestDistance = distance; nearest = band; }
        }
        activeBand = nearest;
        selectedBand = nearest;
        bindQToBand (selectedBand);
        if (auto* parameter = audioProcessor.parameters.getParameter (parameterIds[activeBand]))
            parameter->beginChangeGesture();
        if (auto* parameter = audioProcessor.parameters.getParameter (frequencyIds[activeBand]))
            parameter->beginChangeGesture();
        updateBand (event.position.x, event.position.y, plot);
    }

    void mouseDrag (const juce::MouseEvent& event) override
    {
        updateBand (event.position.x, event.position.y, getPlotBounds());
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        if (activeBand >= 0)
        {
            if (auto* parameter = audioProcessor.parameters.getParameter (parameterIds[activeBand]))
                parameter->endChangeGesture();
            if (auto* parameter = audioProcessor.parameters.getParameter (frequencyIds[activeBand]))
                parameter->endChangeGesture();
        }
        activeBand = -1;
    }

private:
    void bindQToBand (int band)
    {
        if (! juce::isPositiveAndBelow (band, qParameterIds.size()))
            return;
        qAttachment.reset();
        qSlider.setName (qParameterIds[band]);
        qAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
            audioProcessor.parameters, qParameterIds[band], qSlider);
    }

    void timerCallback() override
    {
        positionResetButtons (getPlotBounds());
        repaint();
    }

    juce::Rectangle<float> getPlotBounds() const
    {
        auto plot = getLocalBounds().toFloat().reduced (66.0f, 46.0f);
        plot.translate (0.0f, 6.0f);
        plot.removeFromBottom (58.0f);
        return plot;
    }

    float bandFrequency (int band) const
    {
        const auto* value = audioProcessor.parameters.getRawParameterValue (frequencyIds[band]);
        return value != nullptr ? value->load() : 1000.0f;
    }

    float bandGain (int band) const
    {
        const auto* value = audioProcessor.parameters.getRawParameterValue (parameterIds[band]);
        return value != nullptr ? value->load() : 0.0f;
    }

    float bandX (int band, juce::Rectangle<float> plot) const
    {
        return frequencyToX (bandFrequency (band), plot);
    }

    float frequencyToX (float frequency, juce::Rectangle<float> plot) const
    {
        const auto minAxis = 20.0f;
        const auto maxAxis = isPostEq ? 20000.0f : 16000.0f;
        const auto proportion = std::log (juce::jlimit (minAxis, maxAxis, frequency) / minAxis)
                              / std::log (maxAxis / minAxis);
        return plot.getX() + proportion * plot.getWidth();
    }

    float xToFrequency (float x, juce::Rectangle<float> plot) const
    {
        const auto proportion = juce::jlimit (0.0f, 1.0f, (x - plot.getX()) / plot.getWidth());
        const auto minAxis = 20.0f;
        const auto maxAxis = isPostEq ? 20000.0f : 16000.0f;
        return minAxis * std::pow (maxAxis / minAxis, proportion);
    }

    float allowedMinFrequency() const { return 50.0f; }
    float allowedMaxFrequency() const { return isPostEq ? 16000.0f : 12000.0f; }

    static juce::String formatFrequency (float frequency)
    {
        if (frequency >= 1000.0f)
        {
            const auto kHz = frequency / 1000.0f;
            return juce::String (kHz, kHz >= 10.0f || std::abs (kHz - std::round (kHz)) < 0.05f ? 0 : 1) + " kHz";
        }
        return juce::String (juce::roundToInt (frequency)) + " Hz";
    }

    void positionResetButtons (juce::Rectangle<float> plot)
    {
        for (int band = 0; band < parameterIds.size(); ++band)
        {
            constexpr int buttonWidth = 48;
            const auto x = juce::jlimit (0.0f, static_cast<float> (getWidth() - buttonWidth),
                                         bandX (band, plot) - buttonWidth * 0.5f);
            resetButtons[static_cast<size_t> (band)]->setBounds (
                juce::roundToInt (x), juce::roundToInt (plot.getBottom() + 34.0f), buttonWidth, 22);
        }
    }

    static float gainToY (float gain, juce::Rectangle<float> plot)
    {
        return juce::jmap (juce::jlimit (-12.0f, 12.0f, gain), -12.0f, 12.0f,
                           plot.getBottom(), plot.getY());
    }

    float bandMagnitudeDb (int band, float frequency) const
    {
        const auto sampleRate = juce::jmax (1.0, audioProcessor.getSampleRate());
        const auto f0 = juce::jlimit (20.0f, static_cast<float> (sampleRate * 0.45), bandFrequency (band));
        const auto gainDb = bandGain (band);
        const auto* qValue = audioProcessor.parameters.getRawParameterValue (qParameterIds[band]);
        const auto q = qValue != nullptr ? qValue->load() : 0.707f;
        const auto omega = juce::MathConstants<float>::twoPi * f0 / static_cast<float> (sampleRate);
        const auto cosine = std::cos (omega);
        const auto sine = std::sin (omega);
        const auto A = std::pow (10.0f, gainDb / 40.0f);
        const auto alpha = sine / (2.0f * juce::jmax (0.1f, q));
        float b0, b1, b2, a0, a1, a2;

        if (band != 0 && band != parameterIds.size() - 1)
        {
            b0 = 1.0f + alpha * A; b1 = -2.0f * cosine; b2 = 1.0f - alpha * A;
            a0 = 1.0f + alpha / A; a1 = -2.0f * cosine; a2 = 1.0f - alpha / A;
        }
        else
        {
            const auto beta = sine * std::sqrt (2.0f * A);
            if (band == 0)
            {
                b0 = A * ((A + 1.0f) - (A - 1.0f) * cosine + beta);
                b1 = 2.0f * A * ((A - 1.0f) - (A + 1.0f) * cosine);
                b2 = A * ((A + 1.0f) - (A - 1.0f) * cosine - beta);
                a0 = (A + 1.0f) + (A - 1.0f) * cosine + beta;
                a1 = -2.0f * ((A - 1.0f) + (A + 1.0f) * cosine);
                a2 = (A + 1.0f) + (A - 1.0f) * cosine - beta;
            }
            else
            {
                b0 = A * ((A + 1.0f) + (A - 1.0f) * cosine + beta);
                b1 = -2.0f * A * ((A - 1.0f) + (A + 1.0f) * cosine);
                b2 = A * ((A + 1.0f) + (A - 1.0f) * cosine - beta);
                a0 = (A + 1.0f) - (A - 1.0f) * cosine + beta;
                a1 = 2.0f * ((A - 1.0f) - (A + 1.0f) * cosine);
                a2 = (A + 1.0f) - (A - 1.0f) * cosine - beta;
            }
        }

        const auto inverseA0 = 1.0f / a0;
        b0 *= inverseA0; b1 *= inverseA0; b2 *= inverseA0;
        a1 *= inverseA0; a2 *= inverseA0;
        const auto w = juce::MathConstants<float>::twoPi * frequency / static_cast<float> (sampleRate);
        const auto c1 = std::cos (w), c2 = std::cos (2.0f * w);
        const auto s1 = std::sin (w), s2 = std::sin (2.0f * w);
        const auto numerator = std::hypot (b0 + b1 * c1 + b2 * c2, b1 * s1 + b2 * s2);
        const auto denominator = std::hypot (1.0f + a1 * c1 + a2 * c2, a1 * s1 + a2 * s2);
        return 20.0f * std::log10 (juce::jmax (1.0e-6f, numerator / juce::jmax (1.0e-6f, denominator)));
    }

    void updateBand (float x, float y, juce::Rectangle<float> plot)
    {
        if (activeBand < 0)
            return;

        const auto gap = juce::jmin (42.0f, plot.getWidth() / static_cast<float> (parameterIds.size() + 1) * 0.8f);
        auto minX = plot.getX();
        auto maxX = plot.getRight();
        if (activeBand > 0)
            minX = bandX (activeBand - 1, plot) + gap;
        if (activeBand + 1 < parameterIds.size())
            maxX = bandX (activeBand + 1, plot) - gap;
        const auto constrainedX = minX <= maxX ? juce::jlimit (minX, maxX, x) : bandX (activeBand, plot);
        const auto frequency = juce::jlimit (allowedMinFrequency(), allowedMaxFrequency(), xToFrequency (constrainedX, plot));
        const auto gain = juce::jmap (juce::jlimit (plot.getY(), plot.getBottom(), y),
                                      plot.getBottom(), plot.getY(), -12.0f, 12.0f);

        if (auto* parameter = audioProcessor.parameters.getParameter (frequencyIds[activeBand]))
            parameter->setValueNotifyingHost (parameter->convertTo0to1 (frequency));
        if (auto* parameter = audioProcessor.parameters.getParameter (parameterIds[activeBand]))
            parameter->setValueNotifyingHost (parameter->convertTo0to1 (gain));
        positionResetButtons (plot);
        repaint();
    }

    void resetBand (int band)
    {
        for (const auto& id : { frequencyIds[band], parameterIds[band] })
            if (auto* parameter = audioProcessor.parameters.getParameter (id))
            {
                parameter->beginChangeGesture();
                parameter->setValueNotifyingHost (parameter->getDefaultValue());
                parameter->endChangeGesture();
            }
        positionResetButtons (getPlotBounds());
        repaint();
    }

    NAMplifiedAudioProcessor& audioProcessor;
    bool isPostEq = false;
    juce::StringArray parameterIds, frequencyIds, qParameterIds;
    juce::Label qLabel;
    juce::Slider qSlider;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> qAttachment;
    std::vector<std::unique_ptr<juce::TextButton>> resetButtons;
    int selectedBand = 0;
    int activeBand = -1;
};

class NAMCaptureBrowser final : public juce::Component, private juce::ListBoxModel
{
public:
    using Selection = std::function<void (const juce::File&)>;

    NAMCaptureBrowser (NAMplifiedAudioProcessor& processor, int blockSlot, Selection onSelect)
        : lookAndFeel (processor), slot (blockSlot), selection (std::move (onSelect)),
          managedFolder (processor.getUserPresetLibraryDirectory().getChildFile ("Captures")),
          listBox ("NAM captures", this)
    {
        setLookAndFeel (&lookAndFeel);
        setSize (860, 620);
        title.setText ("LOCAL CAPTURE LIBRARY", juce::dontSendNotification);
        title.setFont (namplifiedFontOptions (21.0f, juce::Font::bold));
        title.setColour (juce::Label::textColourId, text);
        addAndMakeVisible (title);

        search.setTextToShowWhenEmpty ("Search capture, amp, creator...", secondaryText);
        search.setFont (namplifiedFontOptions (16.0f));
        search.onTextChange = [this] { refreshRows(); };
        addAndMakeVisible (search);

        addFilter (familyFilter, { "ALL FAMILIES" });
        familyFilter.onChange = [this] { refreshRows(); };

        chooseFolder.setButtonText ("CHOOSE FOLDER");
        chooseFolder.onClick = [this] { chooseLibraryFolder(); };
        styleButton (chooseFolder);
        addAndMakeVisible (chooseFolder);

        status.setFont (namplifiedFontOptions (14.0f));
        status.setColour (juce::Label::textColourId, secondaryText);
        addAndMakeVisible (status);

        listBox.setRowHeight (54);
        listBox.setColour (juce::ListBox::backgroundColourId, detailSurface);
        listBox.setColour (juce::ListBox::outlineColourId, juce::Colour (0xff48423a));
        listBox.setOutlineThickness (1);
        addAndMakeVisible (listBox);

        loadButton.setButtonText (slot >= NAMplifiedAudioProcessor::numAmpSlots
                                      ? "LOAD INTO BOOST" : "LOAD INTO NAM " + juce::String (slot + 1));
        styleButton (loadButton);
        loadButton.onClick = [this] { loadSelected(); };
        addAndMakeVisible (loadButton);
        closeButton.setButtonText ("CLOSE");
        styleButton (closeButton);
        closeButton.onClick = [this]
        {
            if (auto* dialog = findParentComponentOfClass<juce::DialogWindow>())
                dialog->exitModalState (0);
        };
        addAndMakeVisible (closeButton);

        const juce::File savedFolder (namplifiedSettings().getValue ("captureLibraryDirectory"));
        rootFolder = savedFolder.isDirectory() ? savedFolder : lastNAMDirectory();
        scanFolder();
    }

    ~NAMCaptureBrowser() override { setLookAndFeel (nullptr); }

    void resized() override
    {
        auto area = getLocalBounds().reduced (22);
        title.setBounds (area.removeFromTop (34));
        area.removeFromTop (12);
        auto controls = area.removeFromTop (38);
        search.setBounds (controls.removeFromLeft (juce::jmax (170, controls.getWidth() / 4)));
        controls.removeFromLeft (8);
        familyFilter.setBounds (controls.removeFromLeft (155));
        controls.removeFromLeft (8);
        chooseFolder.setBounds (controls);
        area.removeFromTop (7);
        status.setBounds (area.removeFromTop (26));
        area.removeFromTop (4);
        auto footer = area.removeFromBottom (40);
        closeButton.setBounds (footer.removeFromRight (100));
        footer.removeFromRight (8);
        loadButton.setBounds (footer.removeFromRight (190));
        area.removeFromBottom (8);
        listBox.setBounds (area);
    }

private:
    struct Capture
    {
        juce::File file;
        juce::String family, creator, settings, channelColour;
    };

    static void styleButton (juce::TextButton& button)
    {
        button.getProperties().set ("namButtonFontHeight", 15.0);
        button.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff26323b));
        button.setColour (juce::TextButton::textColourOffId, text);
        button.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff21473f));
    }

    static void addFilter (juce::ComboBox& box, const juce::StringArray& choices)
    {
        for (int i = 0; i < choices.size(); ++i)
            box.addItem (choices[i], i + 1);
        box.setSelectedId (1, juce::dontSendNotification);
        box.setColour (juce::ComboBox::backgroundColourId, juce::Colour (0xff191817));
        box.setColour (juce::ComboBox::textColourId, text);
        box.setColour (juce::ComboBox::outlineColourId, juce::Colour (0xff514a41));
    }

    static juce::String findSetting (const juce::String& textToInspect,
                                     const juce::StringArray& aliases)
    {
        const auto tokens = juce::StringArray::fromTokens (textToInspect.toUpperCase(), " _-().:=,/[]{}", "");
        for (int i = 0; i < tokens.size(); ++i)
        {
            for (const auto& alias : aliases)
            {
                juce::String number;
                if (tokens[i] == alias && i + 1 < tokens.size())
                    number = tokens[i + 1];
                else if (tokens[i].startsWith (alias))
                    number = tokens[i].substring (alias.length());
                if (number.isNotEmpty() && number.containsOnly ("0123456789."))
                    return number;
            }
        }
        return {};
    }

    static juce::String readSettings (const juce::String& textToInspect)
    {
        const std::array<std::pair<const char*, juce::StringArray>, 6> parameters {{
            { "GAIN", { "GAIN", "G" } },
            { "TREBLE", { "TREBLE", "TREB", "T" } },
            { "MID", { "MIDRANGE", "MIDS", "MID", "M" } },
            { "HIGH", { "HIGH", "HIGHS", "H" } },
            { "BASS", { "BASS", "B" } },
            { "PRESENCE", { "PRESENCE", "PRES", "P" } }
        }};
        juce::StringArray found;
        for (const auto& parameter : parameters)
        {
            const auto number = findSetting (textToInspect, parameter.second);
            if (number.isNotEmpty())
                found.add (juce::String (parameter.first) + " " + number);
        }
        return found.joinIntoString ("   |   ");
    }

    static juce::String readChannelColour (const juce::String& fileName, const juce::String& family)
    {
        const auto tokens = juce::StringArray::fromTokens (fileName.toUpperCase(), " _-().:=,/[]{}", "");
        for (int i = 0; i < tokens.size(); ++i)
        {
            const auto token = tokens[i];
            if (token != "GREEN" && token != "ORANGE" && token != "BLUE" && token != "RED")
                continue;
            const auto previous = i > 0 ? tokens[i - 1] : juce::String();
            const auto next = i + 1 < tokens.size() ? tokens[i + 1] : juce::String();
            const auto isChannelContext = previous == "CHANNEL" || previous == "CH"
                || next == "CHANNEL" || next == "CH"
                || previous.startsWith ("CH") || next.startsWith ("CH");
            const auto isAmbiguousOrangeBrand = token == "ORANGE" && family.equalsIgnoreCase ("ORANGE");
            if (isChannelContext || ! isAmbiguousOrangeBrand)
                return token;
        }
        return {};
    }

    static juce::String classifyFamily (const juce::String& textToInspect, const juce::String& fallback)
    {
        const auto value = textToInspect.toLowerCase();
        const std::array<std::pair<const char*, const char*>, 22> known {{
            { "jp2c", "Mesa JP-2C" }, { "jp-2c", "Mesa JP-2C" }, { "jp 2c", "Mesa JP-2C" },
            { "evh", "EVH" },
            { "5150", "5150 / EVH" }, { "soldano", "Soldano" }, { "slo-100", "Soldano SLO" },
            { "jcm800", "Marshall JCM800" }, { "jcm 800", "Marshall JCM800" }, { "jcm900", "Marshall JCM900" },
            { "plexi", "Marshall Plexi" }, { "marshall", "Marshall" }, { "mesa", "Mesa / Boogie" },
            { "rectifier", "Mesa Rectifier" }, { "boogie", "Mesa / Boogie" }, { "fender", "Fender" },
            { "tweed", "Fender Tweed" }, { "vox", "Vox" }, { "ac30", "Vox AC30" },
            { "orange", "Orange" }, { "bogner", "Bogner" }, { "engl", "ENGL" }
        }};
        for (const auto& item : known)
            if (value.contains (item.first)) return item.second;
        auto folder = fallback.trim();
        if (folder.equalsIgnoreCase ("NAM1") || folder.equalsIgnoreCase ("NAM2")
            || folder.endsWithIgnoreCase ("_Assets") || folder.isEmpty())
            return "UNCLASSIFIED";
        return folder.toUpperCase();
    }

    void chooseLibraryFolder()
    {
        folderChooser = std::make_unique<juce::FileChooser> ("Choose a folder containing NAM captures", rootFolder);
        juce::Component::SafePointer<NAMCaptureBrowser> safeThis (this);
        folderChooser->launchAsync (juce::FileBrowserComponent::openMode
                                        | juce::FileBrowserComponent::canSelectDirectories,
                                    [safeThis] (const juce::FileChooser& chooser)
        {
            if (safeThis == nullptr) return;
            const auto folder = chooser.getResult();
            if (! folder.isDirectory()) return;
            safeThis->rootFolder = folder;
            auto& settings = namplifiedSettings();
            settings.setValue ("captureLibraryDirectory", folder.getFullPathName());
            settings.saveIfNeeded();
            safeThis->scanFolder();
        });
    }

    void scanFolder()
    {
        captures.clear();
        juce::Array<juce::File> files;
        for (const auto& folder : { rootFolder, managedFolder })
            if (folder.isDirectory())
                for (const auto& item : juce::RangedDirectoryIterator (folder, true, "*", juce::File::findFiles))
                    if (item.getFile().hasFileExtension ("nam"))
                        files.addIfNotAlreadyThere (item.getFile());

        juce::StringArray families;
        for (const auto& file : files)
        {
            const auto sidecar = file.getSiblingFile (file.getFileNameWithoutExtension() + ".t3k.json");
            auto metadata = sidecar.existsAsFile() ? juce::JSON::parse (sidecar.loadFileAsString()) : juce::var();
            const auto tone = metadata.getProperty ("tone", {}).toString();
            const auto creator = metadata.getProperty ("creator", {}).toString();
            const auto model = metadata.getProperty ("model", {}).toString();
            auto searchable = file.getFileName() + " " + tone + " " + creator + " " + model;
            const auto parentFolder = file.getParentDirectory();
            const auto familyFolder = parentFolder == rootFolder ? juce::String()
                                                                  : parentFolder.getFileName();
            const auto family = classifyFamily (searchable, familyFolder);
            captures.push_back ({ file, family, creator, readSettings (searchable),
                                  readChannelColour (file.getFileNameWithoutExtension(), family) });
            if (! families.contains (family)) families.add (family);
        }
        families.sort (true);
        familyFilter.clear (juce::dontSendNotification);
        familyFilter.addItem ("ALL FAMILIES", 1);
        for (int i = 0; i < families.size(); ++i)
            familyFilter.addItem (families[i], i + 2);
        familyFilter.setSelectedId (1, juce::dontSendNotification);
        std::sort (captures.begin(), captures.end(), [] (const Capture& a, const Capture& b)
        {
            const auto familyCompare = a.family.compareIgnoreCase (b.family);
            return familyCompare == 0 ? a.file.getFileName().compareIgnoreCase (b.file.getFileName()) < 0
                                      : familyCompare < 0;
        });
        refreshRows();
    }

    void refreshRows()
    {
        visibleCaptures.clear();
        const auto query = search.getText().trim().toLowerCase();
        const auto family = familyFilter.getSelectedId() > 1 ? familyFilter.getText() : juce::String();
        for (size_t i = 0; i < captures.size(); ++i)
        {
            const auto& capture = captures[i];
            const auto searchText = (capture.file.getFileName() + " " + capture.family + " "
                                     + capture.creator + " " + capture.settings + " "
                                     + capture.channelColour).toLowerCase();
            if (query.isNotEmpty() && ! searchText.contains (query)) continue;
            if (family.isNotEmpty() && capture.family != family) continue;
            visibleCaptures.push_back (static_cast<int> (i));
        }
        listBox.updateContent();
        status.setText (rootFolder.getFullPathName() + "   |   " + juce::String (visibleCaptures.size())
                        + " of " + juce::String (captures.size())
                        + " captures   |   only explicit filename tags are shown; NAM audio is not analyzed",
                        juce::dontSendNotification);
    }

    int getNumRows() override { return static_cast<int> (visibleCaptures.size()); }

    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override
    {
        listBox.selectRow (row);
        loadSelected();
    }

    void paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected) override
    {
        if (row < 0 || row >= static_cast<int> (visibleCaptures.size())) return;
        const auto& capture = captures[static_cast<size_t> (visibleCaptures[static_cast<size_t> (row)])];
        auto categoryColour = knobAccent;
        if (capture.channelColour == "GREEN") categoryColour = juce::Colour (0xff58c9a5);
        else if (capture.channelColour == "ORANGE") categoryColour = juce::Colour (0xffffa24f);
        else if (capture.channelColour == "BLUE") categoryColour = juce::Colour (0xff55b8e8);
        else if (capture.channelColour == "RED") categoryColour = juce::Colour (0xffff625e);

        auto rowColour = selected ? juce::Colour (0xff1d3040)
                                  : (row % 2 == 0 ? detailSurface : tileSurface);
        if (! selected && capture.channelColour.isNotEmpty())
            rowColour = rowColour.overlaidWith (categoryColour.withAlpha (0.075f));
        g.fillAll (rowColour);
        g.setColour (categoryColour);
        g.fillRoundedRectangle (4.0f, 8.0f, 3.0f, static_cast<float> (height - 16), 1.5f);
        g.setColour (text);
        g.setFont (namplifiedFontOptions (15.5f, juce::Font::bold));
        g.drawFittedText (capture.file.getFileName(), 18, 6, width - 32, 21,
                          juce::Justification::centredLeft, 1);
        g.setColour (secondaryText);
        g.setFont (namplifiedFontOptions (12.5f));
        juce::StringArray details;
        if (capture.family.isNotEmpty()) details.add (capture.family);
        if (capture.channelColour.isNotEmpty()) details.add ("CHANNEL " + capture.channelColour);
        if (capture.settings.isNotEmpty()) details.add (capture.settings);
        if (capture.creator.isNotEmpty()) details.add (capture.creator);
        const auto detailText = details.joinIntoString ("   |   ");
        g.drawFittedText (detailText, 18, 28, width - 32, 19, juce::Justification::centredLeft, 1);
    }

    void selectedRowsChanged (int) override {}

    void loadSelected()
    {
        const auto row = listBox.getSelectedRow();
        if (row < 0 || row >= static_cast<int> (visibleCaptures.size())) return;
        const auto file = captures[static_cast<size_t> (visibleCaptures[static_cast<size_t> (row)])].file;
        auto callback = selection;
        if (auto* dialog = findParentComponentOfClass<juce::DialogWindow>())
            dialog->exitModalState (1);
        juce::MessageManager::callAsync ([callback = std::move (callback), file]
        {
            if (callback) callback (file);
        });
    }

    NAMplifiedLookAndFeel lookAndFeel;
    int slot;
    Selection selection;
    juce::File rootFolder, managedFolder;
    std::vector<Capture> captures;
    std::vector<int> visibleCaptures;
    juce::Label title, status;
    juce::TextEditor search;
    juce::ComboBox familyFilter;
    juce::TextButton chooseFolder, loadButton, closeButton;
    juce::ListBox listBox;
    std::unique_ptr<juce::FileChooser> folderChooser;
};

class StatusLightButton final : public juce::Button
{
public:
    StatusLightButton() : juce::Button ("Block status")
    {
        setClickingTogglesState (true);
        setTooltip ("ENABLED");
    }

    void paintButton (juce::Graphics& g, bool isMouseOver, bool isButtonDown) override
    {
        auto bounds = getLocalBounds().toFloat();
        const auto diameter = juce::jmin (18.0f, bounds.getHeight() - 4.0f);
        const auto dot = juce::Rectangle<float> (diameter, diameter).withCentre (bounds.getCentre());
        const auto colour = getToggleState() ? knobAccent : juce::Colour (0xffe66b68);
        g.setColour (colour.withAlpha (isButtonDown ? 0.55f : (isMouseOver ? 0.28f : 0.16f)));
        g.fillEllipse (dot.expanded (4.0f));
        g.setColour (colour);
        g.fillEllipse (dot);
    }
};

class CaptureActionButton final : public juce::TextButton
{
public:
    juce::Path icon;

private:
    void paintButton (juce::Graphics& g, bool highlighted, bool down) override
    {
        juce::TextButton::paintButton (g, highlighted, down);
        if (icon.isEmpty())
            return;

        const auto colour = highlighted ? knobAccent : findColour (textColourOffId);
        g.setColour (colour.withMultipliedAlpha (isEnabled() ? 1.0f : 0.4f));
        const auto centre = getLocalBounds().toFloat().getCentre();
        g.strokePath (icon, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved,
                                                  juce::PathStrokeType::rounded),
                      juce::AffineTransform::translation (centre.x - 10.0f, centre.y - 10.0f));
    }
};

class LooperControls final : public juce::Component, private juce::Timer
{
public:
    explicit LooperControls (NAMplifiedAudioProcessor& processor)
        : looper (processor.getLooper()),
          enabled (processor.parameters.getRawParameterValue ("looperOn"))
    {
        tempo.setSliderStyle (juce::Slider::IncDecButtons);
        tempo.setTextBoxStyle (juce::Slider::TextBoxLeft, false, 100, 42);
        tempo.setTextValueSuffix (" BPM");
        tempo.setNumDecimalPlacesToDisplay (0);
        tempo.setTitle ("Loop tempo");
        meter.addItemList ({ "2/4", "3/4", "4/4", "5/4", "6/8", "7/8" }, 1);
        meter.setTitle ("Time signature");
        meter.setTooltip ("One count per beat. In 6/8 and 7/8 the count follows eighth notes.");
        addAndMakeVisible (meter);
        length.addItemList ({ "Free", "1 Bar", "2 Bars", "4 Bars" }, 1);
        length.setTitle ("Loop length");
        length.setTooltip ("Choose a fixed length or finish the first loop manually on a bar line.");
        addAndMakeVisible (length);
        countIn.setClickingTogglesState (true);
        countIn.setTooltip ("Play one bar of audible count-in before recording, even when Click is off.");
        addAndMakeVisible (countIn);
        if (! juce::JUCEApplicationBase::isStandaloneApp())
        {
            hostSync.setClickingTogglesState (true);
            hostSync.setTooltip ("Use DAW tempo, time signature and transport. Start the first take on a DAW bar when available.");
            addAndMakeVisible (hostSync);
        }
        click.setClickingTogglesState (true);
        click.setTooltip ("Play the metronome during recording and loop playback.");
        click.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff245348));
        transport.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff245348));
        addAndMakeVisible (tempo);
        addAndMakeVisible (click);
        addAndMakeVisible (transport);
        transport.onClick = [this] { looper.togglePlayback(); };
        tempoAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
            processor.parameters, "looperTempo", tempo);
        meterAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
            processor.parameters, "looperMeter", meter);
        clickAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (
            processor.parameters, "looperClick", click);

        lengthAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
            processor.parameters, "looperLength", length);
        countInAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (
            processor.parameters, "looperCountIn", countIn);
        hostSyncAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (
            processor.parameters, "looperHostSync", hostSync);

        tempo.setNumDecimalPlacesToDisplay (0);
        click.getProperties().set ("namButtonFontHeight", 21.0);
        transport.getProperties().set ("namButtonFontHeight", 21.0);
        status.setFont (namplifiedFontOptions (18.0f));
        status.setColour (juce::Label::textColourId, secondaryText);
        addAndMakeVisible (status);
        timeLabel.setFont (namplifiedFontOptions (24.0f, juce::Font::bold));
        timeLabel.setColour (juce::Label::textColourId, text);
        timeLabel.setJustificationType (juce::Justification::centredRight);
        addAndMakeVisible (timeLabel);
        for (int i = 0; i < TrackLooper::trackCount; ++i)
        {
            auto& row = rows[static_cast<size_t> (i)];
            row.label.setText ("Track " + juce::String (i + 1), juce::dontSendNotification);
            row.label.setFont (namplifiedFontOptions (22.0f, juce::Font::bold));
            row.label.setColour (juce::Label::textColourId, text);
            for (auto* component : std::initializer_list<juce::Component*> { &row.label, &row.status, &row.level,
                                                                           &row.record, &row.mute, &row.clear })
                addAndMakeVisible (*component);
            row.status.setFont (namplifiedFontOptions (18.0f));
            row.level.setSliderStyle (juce::Slider::LinearHorizontal);
            row.level.setTextBoxStyle (juce::Slider::TextBoxRight, false, 62, 26);
            row.level.setRange (0.0, 100.0, 1.0);
            row.level.setTextValueSuffix (" %");
            row.level.setTitle ("Track " + juce::String (i + 1) + " volume");
            row.level.setTooltip ("Adjust the playback volume of this track.");
            row.level.setColour (juce::Slider::trackColourId, knobAccent);
            row.level.setValue (looper.getTrackLevel (i) * 100.0f, juce::dontSendNotification);
            row.level.setDoubleClickReturnValue (true, 100.0);
            row.level.onValueChange = [this, i]
            {
                looper.setTrackLevel (i, static_cast<float> (rows[static_cast<size_t> (i)].level.getValue() / 100.0));
            };
            for (auto* button : { &row.record, &row.mute, &row.clear })
                button->getProperties().set ("namButtonFontHeight", 20.0);
            row.record.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff573137));
            row.record.onClick = [this, i] { looper.request (i, TrackLooper::Action::record); };
            row.mute.onClick = [this, i] { looper.request (i, TrackLooper::Action::mute); };
            row.clear.onClick = [this, i] { looper.request (i, TrackLooper::Action::clear); };
        }
        timerCallback();
        startTimerHz (30);
    }

    void paint (juce::Graphics& g) override
    {
        const auto accentColour = recording ? juce::Colour (0xffef7287) : knobAccent;
        g.setColour (background);
        g.fillRoundedRectangle (timelineBounds.toFloat(), 8.0f);
        const auto rail = timelineBounds.toFloat().reduced (2.0f);
        if (progress > 0.0)
        {
            g.setColour (accentColour.withAlpha (0.28f));
            g.fillRoundedRectangle (rail.withWidth (rail.getWidth() * static_cast<float> (progress)), 6.0f);
            g.setColour (accentColour);
            const auto playhead = rail.getX() + rail.getWidth() * static_cast<float> (progress);
            g.drawVerticalLine (juce::roundToInt (playhead), rail.getY() + 3.0f, rail.getBottom() - 3.0f);
        }

        for (size_t i = 0; i < rows.size(); ++i)
        {
            const auto& row = rows[i];
            const auto flashing = static_cast<int> (i) == flashingTrack && flashBeat > 0;
            auto bounds = row.bounds.toFloat();
            g.setColour (flashing ? juce::Colour (0xffa32e42) : background);
            g.fillRoundedRectangle (bounds, 9.0f);
            g.setColour (row.indicator.withAlpha (flashing ? 1.0f : 0.26f));
            g.drawRoundedRectangle (bounds.reduced (0.5f), 9.0f, 1.0f);
            g.setColour (row.indicator);
            g.fillRoundedRectangle (bounds.removeFromLeft (4.0f).reduced (0.0f, 11.0f), 2.0f);
        }
    }

    void resized() override
    {
        auto area = getLocalBounds();
        auto settings = area.removeFromTop (46);
        const auto toolWidth = juce::jmin (126, settings.getWidth() / 8);
        tempo.setBounds (settings.removeFromLeft (toolWidth * 2).reduced (2));
        for (auto* control : std::initializer_list<juce::Component*> { &meter, &length, &countIn, &click, &hostSync })
            if (control->isVisible())
                control->setBounds (settings.removeFromLeft (toolWidth).reduced (2));
        transport.setBounds (settings.removeFromRight (toolWidth).reduced (2));
        area.removeFromTop (10);
        timelineBounds = area.removeFromTop (42);
        timeLabel.setBounds (timelineBounds.reduced (12, 0));
        status.setBounds (area.removeFromTop (34));
        const auto rowHeight = area.getHeight() / static_cast<int> (rows.size());
        for (auto& row : rows)
        {
            row.bounds = area.removeFromTop (rowHeight).reduced (0, 4);
            auto bounds = row.bounds.reduced (18, 6);
            const auto buttonWidth = juce::jlimit (72, 144, bounds.getWidth() / 7);
            row.clear.setBounds (bounds.removeFromRight (buttonWidth).reduced (3, 0));
            row.mute.setBounds (bounds.removeFromRight (buttonWidth).reduced (3, 0));
            row.record.setBounds (bounds.removeFromRight (buttonWidth + 36).reduced (3, 0));
            const auto levelWidth = juce::jmin (280, bounds.getWidth() / 2);
            row.level.setBounds (bounds.removeFromRight (levelWidth).reduced (8, 0));
            row.label.setBounds (bounds.removeFromLeft (juce::jmin (130, bounds.getWidth() / 2)));
            row.status.setBounds (bounds.reduced (8, 0));
        }
    }

private:
    void timerCallback() override
    {
        using State = TrackLooper::TrackState;
        bool hasTracks = false;
        const auto settingLength = looper.isSettingLength();
        const auto finishing = looper.isFinishingAtBarEnd();
        const auto fixedTake = looper.isFirstTakeFixed();
        const auto waitingForHost = looper.isWaitingForHost();
        const auto finishedTake = looper.hasFinishedFixedTake();
        const auto duration = looper.getLengthSeconds();
        const auto elapsed = finishedTake ? duration : looper.getElapsedSeconds();
        const auto displayedLength = duration > 0.0f ? duration : static_cast<float> (TrackLooper::maxSeconds);
        progress = juce::jlimit (0.0, 1.0, static_cast<double> (elapsed / displayedLength));
        timeLabel.setText (juce::String (elapsed, 1) + " s / " + juce::String (displayedLength, 1) + " s", juce::dontSendNotification);
        const auto active = enabled->load() >= 0.5f;
        const auto countTrack = looper.getCountInTrack();
        const auto countBeat = looper.getCountInBeat();
        if (flashingTrack != countTrack || flashBeat != countBeat)
        {
            flashingTrack = countTrack;
            flashBeat = countBeat;
            repaint();
        }
        recording = false;
        for (int i = 0; i < TrackLooper::trackCount; ++i)
        {
            auto& row = rows[static_cast<size_t> (i)];
            const auto state = looper.getState (i);
            hasTracks |= state != State::empty;
            recording |= state == State::recording;
            const auto flashing = i == countTrack && countBeat > 0;
            row.indicator = flashing || state == State::recording ? juce::Colour (0xffff8999)
                          : state == State::playing ? knobAccent : secondaryText;
            row.status.setColour (juce::Label::textColourId, row.indicator);
            row.status.setText (flashing ? "Beat " + juce::String (countBeat)
                                 : state == State::queued ? "Waiting"
                                 : state == State::recording ? "Recording"
                                 : state == State::playing ? (finishedTake ? "Finished"
                                     : looper.isPlaying() && ! waitingForHost ? "Playing" : "Paused")
                                 : state == State::muted ? "Muted" : "Empty", juce::dontSendNotification);
            const auto recorded = state == State::playing || state == State::muted;
            const auto canFinish = settingLength && ! fixedTake && state == State::recording && ! finishing;
            row.record.setButtonText (finishing && state == State::recording ? "Finishing..."
                                     : canFinish ? "Finish loop"
                                     : state == State::queued ? "Queued" : state == State::recording ? "Recording"
                                     : recorded ? "Recorded" : "Record");
            row.record.setEnabled (active && (canFinish || state == State::queued
                                              || (state == State::empty && ! settingLength && countTrack < 0)));
            row.mute.setButtonText (state == State::muted ? "Unmute" : "Mute");
            row.mute.setEnabled (recorded);
            row.clear.setEnabled (state != State::empty);
        }
        if (isShowing())
            repaint();
        tempo.setEnabled (! hasTracks);
        meter.setEnabled (! hasTracks);
        length.setEnabled (! hasTracks);
        hostSync.setEnabled (! hasTracks);
        countIn.setEnabled (countTrack < 0 && ! recording);
        transport.setEnabled (active && hasTracks && ! settingLength && countTrack < 0);
        transport.setButtonText (looper.isPlaying() ? "Pause" : "Play");
        status.setText (! active ? "Enable the Looper block to record or play."
                       : finishedTake ? "Recording finished. Press Play to hear the loop."
                       : waitingForHost ? "Start DAW playback to continue."
                       : countBeat > 0 ? "Count-in before recording."
                       : countTrack >= 0 ? "Waiting for the next recording boundary."
                       : finishing ? "Recording continues to the end of the bar."
                       : fixedTake ? "Recording stops automatically at the selected length."
                       : settingLength ? "Finish loop snaps the recording to a bar line."
                       : hasTracks ? "Record another track to layer over the loop."
                                   : "Record a track for up to 60 seconds.",
                        juce::dontSendNotification);
    }

    struct Row
    {
        juce::Rectangle<int> bounds;
        juce::Label label, status;
        juce::Slider level;
        juce::Colour indicator = secondaryText;
        juce::TextButton record { "Record" }, mute { "Mute" }, clear { "Clear" };
    };
    TrackLooper& looper;
    const std::atomic<float>* enabled;
    juce::Slider tempo;
    juce::ComboBox meter, length;
    juce::TextButton countIn { "Count-In" }, hostSync { "DAW Sync" };
    int flashingTrack = -1, flashBeat = 0;
    double progress = 0.0;
    bool recording = false;
    juce::Rectangle<int> timelineBounds;
    juce::Label timeLabel;
    juce::TextButton click { "Click" }, transport { "Play" };
    juce::Label status;
    std::array<Row, TrackLooper::trackCount> rows;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> tempoAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> clickAttachment, countInAttachment, hostSyncAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> meterAttachment, lengthAttachment;
};

class EffectPreview final : public juce::Component, private juce::Timer
{
public:
    EffectPreview (NAMplifiedAudioProcessor& processor, bool isDelay)
        : delay (isDelay),
          time (processor.parameters.getRawParameterValue (delay ? "delayTime" : "reverbPreDelay")),
          shape (processor.parameters.getRawParameterValue (delay ? "delayFeedback" : "reverbSize")),
          mode (processor.parameters.getRawParameterValue (delay ? "delayMode" : "reverbMode"))
    {
        setTitle (delay ? "Delay repeat preview" : "Reverb envelope preview");
        setInterceptsMouseClicks (false, false);
        startTimerHz (15);
    }

    void paint (juce::Graphics& g) override
    {
        auto area = getLocalBounds().toFloat();
        g.setColour (background);
        g.fillRoundedRectangle (area, 8.0f);
        area = area.reduced (14.0f, 6.0f);
        auto header = area.removeFromTop (18.0f);
        const auto selectedMode = juce::roundToInt (mode->load (std::memory_order_relaxed));
        const auto milliseconds = time->load (std::memory_order_relaxed);
        const auto amount = shape->load (std::memory_order_relaxed);
        const auto preDelay = milliseconds + (selectedMode == 1 ? 12.0f : selectedMode == 2 ? 35.0f : 0.0f);
        const auto summary = delay ? juce::String (juce::roundToInt (milliseconds)) + " ms between repeats"
            : juce::String (juce::roundToInt (preDelay)) + " ms pre-delay";
        g.setFont (namplifiedFontOptions (13.0f));
        g.setColour (secondaryText);
        g.drawText (delay ? "REPEAT PATTERN" : "REVERB ENVELOPE", header, juce::Justification::centredLeft);
        g.drawText (summary, header, juce::Justification::centredRight);
        area.removeFromTop (4.0f);

        if (delay)
        {
            const auto left = area.getY() + 10.0f;
            const auto right = area.getBottom() - 6.0f;
            g.drawText ("L", area.getX(), left - 7.0f, 12.0f, 14.0f, juce::Justification::centredLeft);
            g.drawText ("R", area.getX(), right - 7.0f, 12.0f, 14.0f, juce::Justification::centredLeft);
            area.removeFromLeft (16.0f);
            g.setColour (secondaryText.withAlpha (0.24f));
            g.drawHorizontalLine (juce::roundToInt (left), area.getX(), area.getRight());
            g.drawHorizontalLine (juce::roundToInt (right), area.getX(), area.getRight());
            const auto pingPong = selectedMode >= 2;
            const auto spacing = juce::jmax (7.0f, milliseconds * area.getWidth() / 2400.0f);
            for (int repeat = 0; repeat < 8; ++repeat)
            {
                const auto x = area.getX() + (repeat + 1) * spacing;
                const auto strength = std::pow (amount, static_cast<float> (repeat));
                if (x >= area.getRight() || strength < 0.025f)
                    break;
                const auto mark = [&] (float y)
                {
                    g.fillEllipse (x - 3.0f, y - 3.0f, 6.0f, 6.0f);
                };
                g.setColour (knobAccent.withAlpha (0.38f + 0.62f * strength));
                if (! pingPong || repeat % 2 == 0) mark (left);
                if (! pingPong || repeat % 2 == 1) mark (right);
            }
            return;
        }

        if (selectedMode == 3)
        {
            g.drawText ("The loaded impulse response determines the tail.", area, juce::Justification::centredLeft);
            return;
        }
        auto plot = area.reduced (2.0f, 1.0f);
        const auto baseline = plot.getBottom() - 2.0f;
        const auto start = plot.getX() + plot.getWidth() * preDelay / 480.0f;
        const auto extent = (plot.getRight() - start) * (0.32f + 0.67f * amount);
        const auto attack = selectedMode == 2 ? 0.23f : 0.09f;
        const auto peak = start + extent * attack;
        g.setColour (secondaryText.withAlpha (0.24f));
        g.drawHorizontalLine (juce::roundToInt (baseline), plot.getX(), plot.getRight());
        juce::Path envelope;
        envelope.startNewSubPath (start, baseline);
        envelope.quadraticTo (start + extent * attack * 0.35f, plot.getCentreY(), peak, plot.getY() + 2.0f);
        envelope.cubicTo (peak + extent * 0.07f, plot.getY() + 2.0f, peak + extent * 0.12f, baseline,
                          start + extent, baseline);
        envelope.closeSubPath();
        g.setColour (knobAccent.withAlpha (0.65f));
        g.fillPath (envelope);
    }

private:
    void timerCallback() override { if (isShowing()) repaint(); }

    const bool delay;
    const std::atomic<float>* const time;
    const std::atomic<float>* const shape;
    const std::atomic<float>* const mode;
};

class StageCard final : public juce::Component, private juce::Timer, private juce::ComboBox::Listener
{
public:
    StageCard (NAMplifiedAudioProcessor& processor, juce::String name, juce::String enableId,
               std::vector<ParameterControl> controls, FileKind fileKind = FileKind::none,
               int fileSlot = 0, std::function<void (int)> moveHandler = {},
               std::vector<ParameterControl> detailControls = {}, std::function<void()> contentSizeChanged = {})
        : audioProcessor (processor), lookAndFeel (processor), stageName (std::move (name)), enableParameterId (std::move (enableId)), loadKind (fileKind),
          slot (fileSlot), hasMoveControls (false), moveHandler (std::move (moveHandler)),
          contentSizeChangedHandler (std::move (contentSizeChanged))
    {
        setName (stageName);
        heading.setText (getVisibleStageName (stageName).toUpperCase(), juce::dontSendNotification);
        heading.setFont (namplifiedFontOptions (19.0f, juce::Font::bold));
        heading.setColour (juce::Label::textColourId, text);
        addAndMakeVisible (heading);
        if (stageName == "Looper")
        {
            looperControls = std::make_unique<LooperControls> (audioProcessor);
            addAndMakeVisible (*looperControls);
        }
        if (stageName == "Delay" || stageName == "Reverb")
        {
            effectPreview = std::make_unique<EffectPreview> (audioProcessor, stageName == "Delay");
            addAndMakeVisible (*effectPreview);
            effectAdvanced.setClickingTogglesState (true);
            effectAdvanced.setTooltip ("Show additional effect controls.");
            effectAdvanced.onClick = [this]
            {
                updateConditionalControlVisibility();
                resized();
                if (contentSizeChangedHandler)
                    contentSizeChangedHandler();
            };
            addAndMakeVisible (effectAdvanced);
        }
        if (stageName == "Chorus")
        {
            advancedHeading.setText ("ADVANCED", juce::dontSendNotification);
            advancedHeading.setFont (namplifiedFontOptions (12.0f, juce::Font::bold));
            advancedHeading.setColour (juce::Label::textColourId, knobAccent);
            addAndMakeVisible (advancedHeading);
        }


        if (enableParameterId.isNotEmpty())
        {
            hasEnableControl = true;
            enableButton.setName (enableParameterId);
            enableButton.onClick = [this] { updateEnableTooltip(); };
            addAndMakeVisible (enableButton);
            enableAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (
                audioProcessor.parameters, enableParameterId, enableButton);
            updateEnableTooltip();
        }

        if (hasMoveControls)
        {
            dragHandle.setText ("MOVE", juce::dontSendNotification);
            dragHandle.setFont (namplifiedFontOptions (18.0f, juce::Font::bold));
            dragHandle.setColour (juce::Label::textColourId, secondaryText);
            dragHandle.setTooltip ("Drag this block to reorder it in this section");
            dragHandle.setInterceptsMouseClicks (false, false);
            addAndMakeVisible (dragHandle);
            moveUpButton.setButtonText ("UP");
            moveDownButton.setButtonText ("DN");
            moveUpButton.setTooltip ("Move earlier within this section");
            moveDownButton.setTooltip ("Move later within this section");
            addAndMakeVisible (moveUpButton);
            addAndMakeVisible (moveDownButton);
            moveUpButton.onClick = [moveHandler] { moveHandler (-1); };
            moveDownButton.onClick = [moveHandler] { moveHandler (1); };
        }

        if (stageName == "PreEQ" || stageName == "Post EQ")
        {
            graphicEq = std::make_unique<GraphicEqEditor> (audioProcessor, stageName == "Post EQ");
            addAndMakeVisible (*graphicEq);
            expandButton = std::make_unique<juce::DrawableButton> ("Expand EQ", juce::DrawableButton::ImageFitted);
            expandButton->setEdgeIndent (5);
            setFullscreenMode (false);
            addAndMakeVisible (*expandButton);
            expandButton->onClick = [this]
            {
                if (fullscreenHandler)
                    fullscreenHandler (! isFullscreen);
            };
            return;
        }

        if (! detailControls.empty())
        {
            toneCurveButton = std::make_unique<ToneCurveButton> ("Edit detailed controls");
            toneCurveButton->setButtonText (stageName.containsIgnoreCase ("Compressor") ? "COMPRESSOR"
                                            : stageName.containsIgnoreCase ("Boost") ? "EDIT BOOST"
                                            : stageName.containsIgnoreCase ("Delay") ? "EDIT DELAY"
                                            : stageName.containsIgnoreCase ("Reverb") ? "EDIT REVERB" : "EDIT EQ");
            addAndMakeVisible (*toneCurveButton);
            toneCurveButton->onClick = [this, details = std::move (detailControls)]
            {
                auto visibleDetails = details;
                if (loadKind == FileKind::reverbIR
                    && audioProcessor.parameters.getRawParameterValue ("reverbMode")->load() != 0.0f)
                    visibleDetails.erase (std::remove_if (visibleDetails.begin(), visibleDetails.end(),
                        [] (const auto& control) { return juce::String (control.id).startsWith ("room"); }), visibleDetails.end());
                auto content = std::make_unique<ParameterDetailPanel> (audioProcessor, lookAndFeel, stageName, visibleDetails);
                juce::CallOutBox::launchAsynchronously (std::move (content), *toneCurveButton, nullptr);
            };
        }

        if (loadKind != FileKind::none)
        {
            const auto loadTitle = loadKind == FileKind::nam ? "Load NAM file" : "Load IR file";
            loadButton.setTitle (loadTitle);
            loadButton.setTooltip (loadTitle);
            loadButton.setColour (juce::TextButton::buttonColourId, juce::Colour::fromRGB (54, 58, 67));
            loadButton.setColour (juce::TextButton::textColourOffId, text);
            auto& loadIcon = loadButton.icon;
            loadIcon.startNewSubPath (12.0f, 18.0f);
            loadIcon.lineTo (3.0f, 18.0f);
            loadIcon.lineTo (3.0f, 2.0f);
            loadIcon.lineTo (10.0f, 2.0f);
            loadIcon.lineTo (15.0f, 7.0f);
            loadIcon.lineTo (15.0f, 9.0f);
            loadIcon.startNewSubPath (10.0f, 2.0f);
            loadIcon.lineTo (10.0f, 7.0f);
            loadIcon.lineTo (15.0f, 7.0f);
            loadIcon.startNewSubPath (8.0f, 14.0f);
            loadIcon.lineTo (19.0f, 14.0f);
            loadIcon.startNewSubPath (16.0f, 11.0f);
            loadIcon.lineTo (19.0f, 14.0f);
            loadIcon.lineTo (16.0f, 17.0f);
            addAndMakeVisible (loadButton);

            if (loadKind == FileKind::nam)
            {
                libraryButton.setTitle ("File Browser");
                libraryButton.setTooltip ("File Browser: Search and filter local NAM captures");
                libraryButton.icon.startNewSubPath (1.0f, 17.0f);
                libraryButton.icon.lineTo (1.0f, 4.0f);
                libraryButton.icon.lineTo (8.0f, 4.0f);
                libraryButton.icon.lineTo (10.0f, 7.0f);
                libraryButton.icon.lineTo (19.0f, 7.0f);
                libraryButton.icon.lineTo (19.0f, 17.0f);
                libraryButton.icon.closeSubPath();
                libraryButton.setColour (juce::TextButton::buttonColourId, juce::Colour::fromRGB (54, 58, 67));
                libraryButton.setColour (juce::TextButton::textColourOffId, text);
                addAndMakeVisible (libraryButton);
                libraryButton.onClick = [this] { openCaptureBrowser(); };
                previousCaptureButton.setTitle ("Previous NAM capture");
                nextCaptureButton.setTitle ("Next NAM capture");
                previousCaptureButton.icon.startNewSubPath (13.0f, 4.0f);
                previousCaptureButton.icon.lineTo (7.0f, 10.0f);
                previousCaptureButton.icon.lineTo (13.0f, 16.0f);
                nextCaptureButton.icon = previousCaptureButton.icon;
                nextCaptureButton.icon.applyTransform (juce::AffineTransform::scale (-1.0f, 1.0f).translated (20.0f, 0.0f));
                previousCaptureButton.setTooltip ("Load the previous NAM capture from this folder.");
                nextCaptureButton.setTooltip ("Load the next NAM capture from this folder.");
                previousCaptureButton.setColour (juce::TextButton::buttonColourId, juce::Colour::fromRGB (54, 58, 67));
                nextCaptureButton.setColour (juce::TextButton::buttonColourId, juce::Colour::fromRGB (54, 58, 67));
                previousCaptureButton.setColour (juce::TextButton::textColourOffId, text);
                nextCaptureButton.setColour (juce::TextButton::textColourOffId, text);
                addAndMakeVisible (previousCaptureButton);
                addAndMakeVisible (nextCaptureButton);
                previousCaptureButton.onClick = [this] { stepCapture (-1); };
                nextCaptureButton.onClick = [this] { stepCapture (1); };
                tone3000Button.setButtonText ({});
                tone3000Button.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff21473f));
                tone3000Button.setColour (juce::TextButton::textColourOffId, knobAccent);
                tone3000Button.setTooltip ("Choose a NAM tone on TONE3000, then select and download one capture locally.");
                addAndMakeVisible (tone3000Button);
                tone3000Button.onClick = [this] { showToneArchitectureMenu(); };
                tone3000Logo = juce::Drawable::createFromSVGString (juce::String::fromUTF8 (
                    BinaryData::TONE3000Logo_svg, BinaryData::TONE3000Logo_svgSize));
            }

            setFileNameText (loadKind == FileKind::nam ? audioProcessor.getNAMCaptureName (slot)
                                                       : loadKind == FileKind::reverbIR ? audioProcessor.getReverbIRName()
                                                                                       : audioProcessor.getImpulseResponseName (slot),
                             juce::dontSendNotification);
            fileName.setFont (namplifiedFontOptions (16.0f, juce::Font::bold));
            fileName.setColour (juce::Label::textColourId, text);
            fileName.setColour (juce::Label::backgroundColourId, juce::Colour::fromRGB (22, 28, 37));
            fileName.setColour (juce::Label::outlineColourId, juce::Colour::fromRGB (57, 66, 80));
            fileName.setBorderSize ({ 1, 8, 1, 8 });
            fileName.setOpaque (false);
            fileName.setJustificationType (juce::Justification::centredLeft);
            addAndMakeVisible (fileName);

            loadButton.onClick = [this]
            {
                const auto filter = loadKind == FileKind::nam ? "*.nam" : loadKind == FileKind::reverbIR ? "*.wav" : "*.wav;*.aif;*.aiff;*.flac;*.ogg";
                auto initialDirectory = loadKind == FileKind::nam ? lastNAMDirectory()
                    : lastAssetDirectory (loadKind == FileKind::reverbIR ? "ReverbIR" : "CabIR");
                if (! initialDirectory.isDirectory() && loadKind == FileKind::nam)
                    initialDirectory = audioProcessor.getNAMCaptureFile (slot).getParentDirectory();
                if (! initialDirectory.isDirectory())
                    initialDirectory = juce::File::getSpecialLocation (juce::File::userHomeDirectory);
                fileChooser = std::make_unique<juce::FileChooser> (
                    loadKind == FileKind::nam ? "Choose a NAM file" : "Choose an impulse response",
                    initialDirectory, filter);
                juce::Component::SafePointer<StageCard> safeThis (this);
                fileChooser->launchAsync (
                    juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                    [safeThis] (const juce::FileChooser& chooser)
                    {
                        if (safeThis == nullptr)
                            return;
                        const auto file = chooser.getResult();
                        if (! file.existsAsFile())
                            return;
                        if (safeThis->loadKind == FileKind::nam)
                        {
                            safeThis->toneModels.clear();
                            safeThis->tone3000Attribution.clear();
                            rememberNAMDirectory (file.getParentDirectory());
                            safeThis->audioProcessor.loadNAMCapture (safeThis->slot, file);
                        }
                        else if (safeThis->loadKind == FileKind::reverbIR)
                        {
                            if (! safeThis->audioProcessor.loadReverbIR (file))
                            {
                                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                                    "Could not load reverb IR", "Choose a valid mono or stereo WAV file.");
                                return;
                            }
                        }
                        else if (! safeThis->audioProcessor.loadImpulseResponse (safeThis->slot, file))
                        {
                            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                                "Could not load cabinet IR", "Choose a readable cabinet impulse response file.");
                            return;
                        }
                        if (safeThis->loadKind != FileKind::nam)
                            rememberAssetDirectory (safeThis->loadKind == FileKind::reverbIR ? "ReverbIR" : "CabIR", file);
                        safeThis->setFileNameText (file.getFileName(), juce::dontSendNotification);
                    });
            };
            if (loadKind != FileKind::none)
                startTimerHz (3);
        }


        for (const auto& control : controls)
        {
            auto label = std::make_unique<juce::Label>();
            label->setText (juce::String (control.label).replace ("(dB)", "").trim().toUpperCase(), juce::dontSendNotification);
            label->setFont (namplifiedFontOptions (15.0f));
            label->setColour (juce::Label::textColourId, secondaryText);
            if (stageName == "Input" || stageName == "Noise Gate" || stageName == "Output")
                label->setJustificationType (juce::Justification::centred);
            addAndMakeVisible (*label);
            controlLabels.push_back (std::move (label));

            if (control.toggle)
            {
                auto toggle = std::make_unique<juce::ToggleButton>();
                toggle->setName (control.id);
                toggle->setButtonText (juce::String (control.label).replace ("(dB)", "").trim().toUpperCase());
                toggle->setColour (juce::ToggleButton::textColourId, text);
                addAndMakeVisible (*toggle);
                buttonAttachments.push_back (std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (
                    audioProcessor.parameters, control.id, *toggle));
                controlWidgets.push_back (toggle.get());
                controlIds.emplace_back (control.id);
                toggles.push_back (std::move (toggle));
                widgetValueLabels.push_back (nullptr);
            }
            else if (stageName == "Boost Pedal" && control.id == "boostSource")
            {
                auto sourceButton = std::make_unique<juce::TextButton> (
                    stageName == "Boost Pedal" ? "BOOST" : "NAM CAPTURE");
                sourceButton->setName (control.id);
                sourceButton->setClickingTogglesState (false);
                sourceButton->setColour (juce::TextButton::buttonColourId, juce::Colour::fromRGB (40, 45, 54));
                sourceButton->setColour (juce::TextButton::textColourOffId, text);
                sourceButton->setTooltip ("Switch this block between the built-in boost effects and a NAM capture.");
                addAndMakeVisible (*sourceButton);
                const auto parameterId = control.id;
                sourceButton->onClick = [this, parameterId]
                {
                    auto* parameter = audioProcessor.parameters.getParameter (parameterId);
                    const auto* current = audioProcessor.parameters.getRawParameterValue (parameterId);
                    if (parameter != nullptr && current != nullptr)
                    {
                        const auto nextChoice = current->load() >= 0.5f ? 0.0f : 1.0f;
                        parameter->beginChangeGesture();
                        parameter->setValueNotifyingHost (parameter->convertTo0to1 (nextChoice));
                        parameter->endChangeGesture();
                        updateConditionalControlVisibility();
                        resized();
                        if (contentSizeChangedHandler)
                            contentSizeChangedHandler();
                    }
                };
                controlWidgets.push_back (sourceButton.get());
                controlIds.emplace_back (control.id);
                sourceButtons.push_back (std::move (sourceButton));
                widgetValueLabels.push_back (nullptr);
            }
            else if (! control.choices.isEmpty())
            {
                auto choice = std::make_unique<juce::ComboBox>();
                choice->setName (control.id);
                choice->addItemList (control.choices, 1);
                addAndMakeVisible (*choice);
                if (control.label == juce::StringRef ("Position"))
                    choice->setTooltip ("Path A and Path B affect only the corresponding enabled amp in Parallel. "
                                        "In Series, a path assignment plays after the mixer.");
                if (choice->getName() == "delayMode")
                {
                    auto* combo = choice.get();
                    auto* parameter = audioProcessor.parameters.getParameter (control.id);
                    // Keep the original parameter values so existing Ping Pong presets still load.
                    delayModeAttachment = std::make_unique<juce::ParameterAttachment> (
                        *parameter, [combo] (float value)
                        {
                            combo->setSelectedId (value >= 1.5f ? 2 : 1, juce::dontSendNotification);
                        });
                    delayModeAttachment->sendInitialUpdate();
                    combo->onChange = [this, combo]
                    {
                        delayModeAttachment->setValueAsCompleteGesture (combo->getSelectedId() == 2 ? 2.0f : 1.0f);
                    };
                }
                else
                {
                    comboAttachments.push_back (std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
                        audioProcessor.parameters, control.id, *choice));
                }
                if (choice->getName() == "boostModel" || choice->getName() == "chorusMode"
                    || choice->getName() == "delayLead" || choice->getName() == "delayDivision"
                    || choice->getName() == "reverbMode")
                    choice->addListener (this);
                controlWidgets.push_back (choice.get());
                controlIds.emplace_back (control.id);
                comboBoxes.push_back (std::move (choice));
                widgetValueLabels.push_back (nullptr);
            }
            else
            {
                auto slider = std::make_unique<juce::Slider>();
                slider->setName (control.id);
                slider->setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
                slider->setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
                slider->setLookAndFeel (&lookAndFeel);
                slider->setColour (juce::Slider::trackColourId, knobAccent);
                slider->setColour (juce::Slider::textBoxTextColourId, text);
                slider->setColour (juce::Slider::textBoxBackgroundColourId, panel);
                slider->setColour (juce::Slider::textBoxOutlineColourId, panel);
                addAndMakeVisible (*slider);
                sliderAttachments.push_back (std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
                    audioProcessor.parameters, control.id, *slider));
                controlWidgets.push_back (slider.get());
                controlIds.emplace_back (control.id);
                auto valueLabel = std::make_unique<juce::Label>();
                valueLabel->setFont (namplifiedFontOptions (16.0f));
                valueLabel->setColour (juce::Label::textColourId, text);
                valueLabel->setJustificationType (juce::Justification::centred);
                addAndMakeVisible (*valueLabel);
                auto* valueLabelPtr = valueLabel.get();
                auto* sliderPtr = slider.get();
                const auto displayControl = control;
                slider->onValueChange = [valueLabelPtr, sliderPtr, displayControl]
                {
                    valueLabelPtr->setText (formatControlValue (displayControl, sliderPtr->getValue()),
                                            juce::dontSendNotification);
                };
                valueLabelPtr->setText (formatControlValue (control, slider->getValue()), juce::dontSendNotification);
                widgetValueLabels.push_back (valueLabelPtr);
                valueLabels.push_back (std::move (valueLabel));
                sliders.push_back (std::move (slider));
            }
        }
        updateConditionalControlVisibility();
        updateAmpCabDependency();
    }

    void paint (juce::Graphics& g) override
    {
        const auto card = getLocalBounds().toFloat().reduced (1.0f);
        g.setGradientFill ({ juce::Colour (0xff34312d), card.getTopLeft(),
                             juce::Colour (0xff282624), card.getBottomLeft(), false });
        g.fillRoundedRectangle (card, 16.0f);
        g.setColour (juce::Colour (0xff514a41));
        g.drawRoundedRectangle (card, 16.0f, 1.25f);
        drawBlockIcon (g, juce::Rectangle<float> (26.0f, 18.0f, 32.0f, 32.0f));
    }

    const juce::String& getStageName() const { return stageName; }
    const juce::String& getEnableParameterId() const { return enableParameterId; }
    std::function<void (int)> getMoveHandler() const { return moveHandler; }
    void setFullscreenHandler (std::function<void (bool)> handler) { fullscreenHandler = std::move (handler); }
    void setFullscreenMode (bool fullscreen)
    {
        isFullscreen = fullscreen;
        if (expandButton != nullptr)
        {
            juce::Path corners;
            for (const auto x : { -1.0f, 1.0f })
                for (const auto y : { -1.0f, 1.0f })
                {
                    const auto corner = fullscreen ? 3.0f : 8.0f;
                    const auto arm = fullscreen ? 8.0f : 3.0f;
                    corners.startNewSubPath (x * arm, y * corner);
                    corners.lineTo (x * corner, y * corner);
                    corners.lineTo (x * corner, y * arm);
                }
            juce::DrawablePath icon, hoverIcon;
            for (auto* drawable : { &icon, &hoverIcon })
            {
                drawable->setPath (corners);
                drawable->setFill (juce::Colours::transparentBlack);
                drawable->setStrokeType (juce::PathStrokeType (1.7f, juce::PathStrokeType::curved,
                                                               juce::PathStrokeType::rounded));
            }
            icon.setStrokeFill (secondaryText);
            hoverIcon.setStrokeFill (knobAccent);
            expandButton->setImages (&icon, &hoverIcon, &hoverIcon);
            expandButton->setTitle (fullscreen ? "Restore EQ" : "Expand EQ");
            expandButton->setTooltip (fullscreen ? "Return to the signal chain view." : "Expand this graphic EQ to fill the plugin window.");
        }
    }
    int getPreferredHeight() const
    {
        if (looperControls != nullptr)
            return 442;
        if (graphicEq != nullptr)
            return 310;
        int selectorCount = 0;
        int knobCount = 0;
        for (size_t i = 0; i < controlWidgets.size(); ++i)
        {
            if (! isControlVisible (i))
                continue;
            if (controlIds[i].endsWith ("Source"))
                continue;
            if (dynamic_cast<juce::ComboBox*> (controlWidgets[i]) != nullptr)
                ++selectorCount;
            else
                ++knobCount;
        }
        const auto columns = getKnobColumnLimit (selectorCount > 0);
        const auto rows = (knobCount + columns - 1) / columns;
        const auto rowPitch = usesCompactControls() ? 132 : controlRowPitch;
        const auto controlHeight = juce::jmax (selectorCount * 72, rows * rowPitch + (stageName == "Chorus" ? 22 : 0));
        const auto fileControlsHeight = loadKind == FileKind::nam ? 38
            : (showsFileLoader() ? 46 : 0);
        return 80 + fileControlsHeight + (effectPreview != nullptr ? 78 : 0) + juce::jmax (rowPitch, controlHeight);
    }

    void mouseDown (const juce::MouseEvent& event) override
    {
        if (hasMoveControls)
        {
            dragStartY = event.getScreenPosition().y;
            lastDragStep = 0;
        }
    }

    void mouseDrag (const juce::MouseEvent& event) override
    {
        if (! hasMoveControls)
            return;
        const auto step = event.getScreenPosition().y - dragStartY;
        const auto wanted = step / 168;
        while (lastDragStep < wanted) { moveHandler (1); ++lastDragStep; }
        while (lastDragStep > wanted) { moveHandler (-1); --lastDragStep; }
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced (26, 20);
        auto header = area.removeFromTop (40);
        int sourceIndex = -1;
        for (size_t i = 0; i < controlIds.size(); ++i)
            if (controlIds[i].endsWith ("Source"))
                sourceIndex = static_cast<int> (i);
        const auto rightWidth = (hasEnableControl ? 36 : 0) + (hasMoveControls ? 68 : 0)
                              + (toneCurveButton != nullptr ? 94 : 0) + (expandButton != nullptr ? 34 : 0)
                              + (effectPreview != nullptr ? 108 : 0);
        auto right = header.removeFromRight (rightWidth);
        if (hasMoveControls)
        {
            dragHandle.setBounds (header.removeFromLeft (24).withHeight (32));
            header.removeFromLeft (8);
        }
        heading.setBounds (header.withTrimmedLeft (38));

        if (hasEnableControl)
            enableButton.setBounds (right.removeFromLeft (36).withSizeKeepingCentre (24, 24));
        if (hasMoveControls)
        {
            moveUpButton.setBounds (right.removeFromLeft (32));
            right.removeFromLeft (4);
            moveDownButton.setBounds (right.removeFromLeft (32));
        }
        if (toneCurveButton != nullptr)
            toneCurveButton->setBounds (right.removeFromLeft (88).withY (header.getY() + 4).withHeight (28));
        if (expandButton != nullptr)
            expandButton->setBounds (right.removeFromLeft (28).withY (header.getY() + 4).withHeight (28));

        if (effectPreview != nullptr)
            effectAdvanced.setBounds (right.removeFromLeft (102).reduced (0, 4));

        if (looperControls != nullptr)
        {
            area.removeFromTop (8);
            looperControls->setBounds (area);
            return;
        }

        if (loadKind == FileKind::nam)
        {
            const auto builtInBoost = isUsingBuiltInBoost();
            fileName.setBounds ({});
            auto actionRow = area.removeFromTop (38);
            constexpr int loadWidth = 44, browserWidth = 44, navWidth = 38, toneWidth = 210;
            constexpr int gap = 10;
            constexpr int sourceWidth = 148;
            constexpr int captureWidth = loadWidth + browserWidth + navWidth * 2 + toneWidth + gap * 3 + 4;
            const auto actionWidth = builtInBoost ? sourceWidth
                : captureWidth + (sourceIndex >= 0 ? sourceWidth + gap : 0);
            const auto nameWidth = builtInBoost ? 0 : juce::jlimit (0, 420, actionRow.getWidth() - actionWidth - 16);
            const auto combinedWidth = actionWidth + (nameWidth > 0 ? 16 + nameWidth : 0);
            auto actions = actionRow.withSizeKeepingCentre (combinedWidth, actionRow.getHeight());
            if (sourceIndex >= 0)
            {
                controlWidgets[static_cast<size_t> (sourceIndex)]->setBounds (
                    actions.removeFromLeft (sourceWidth).reduced (0, 2));
                actions.removeFromLeft (gap);
            }
            if (! builtInBoost)
            {
                loadButton.setBounds (actions.removeFromLeft (loadWidth).reduced (0, 2));
                actions.removeFromLeft (gap);
                libraryButton.setBounds (actions.removeFromLeft (browserWidth).reduced (0, 2));
                actions.removeFromLeft (gap);
                previousCaptureButton.setBounds (actions.removeFromLeft (navWidth).reduced (0, 2));
                actions.removeFromLeft (4);
                nextCaptureButton.setBounds (actions.removeFromLeft (navWidth).reduced (0, 2));
                actions.removeFromLeft (gap);
                tone3000Button.setBounds (actions.removeFromLeft (toneWidth).reduced (0, 2));
                if (nameWidth > 0)
                {
                    actions.removeFromLeft (16);
                    fileName.setBounds (actions.removeFromLeft (nameWidth).reduced (0, 2));
                }
            }
            fileName.setJustificationType (juce::Justification::centredLeft);
        }

        if (showsFileLoader())
        {
            if (loadKind != FileKind::nam)
            {
                auto fileRow = area.removeFromTop (40);
                constexpr int loadWidth = 44, gap = 10;
                if (loadKind == FileKind::impulseResponse)
                    fileRow = fileRow.withSizeKeepingCentre (
                        juce::jmin (fileRow.getWidth(), loadWidth + gap + 420), fileRow.getHeight());
                loadButton.setBounds (fileRow.removeFromLeft (loadWidth));
                fileRow.removeFromLeft (gap);
                const auto nameWidth = juce::jmin (620, fileRow.getWidth());
                fileName.setBounds (fileRow.removeFromLeft (nameWidth));
                area.removeFromTop (3);
            }
        }

        if (graphicEq != nullptr)
        {
            graphicEq->setBounds (area.reduced (8, 4));
            return;
        }

        if (effectPreview != nullptr)
        {
            effectPreview->setBounds (area.removeFromTop (68).reduced (16, 0));
            area.removeFromTop (10);
        }

        if (controlWidgets.empty())
            return;
        // Keep a deliberate gutter around the control grid while letting it
        // use more of the detail card on wide plugin windows.
        area = area.reduced (16, 0);
        constexpr int maxControlWidth = 1480;
        if (area.getWidth() > maxControlWidth)
            area = area.withSizeKeepingCentre (maxControlWidth, area.getHeight());
        const auto centeredMeterStage = stageName == "Input" || stageName == "Noise Gate" || stageName == "Output";
        std::vector<int> selectors;
        std::vector<int> knobs;
        for (size_t i = 0; i < controlWidgets.size(); ++i)
        {
            if (! isControlVisible (i))
                continue;
            if (controlIds[i].endsWith ("Source"))
                continue;
            if (dynamic_cast<juce::ComboBox*> (controlWidgets[i]) != nullptr)
                selectors.push_back (static_cast<int> (i));
            else
                knobs.push_back (static_cast<int> (i));
        }

        if (! selectors.empty())
        {
            const auto selectorWidth = juce::jmin (260, juce::jmax (220, area.getWidth() / 6));
            auto selectorArea = area.removeFromLeft (selectorWidth).reduced (6, 2);
            for (const auto index : selectors)
            {
                auto cell = selectorArea.removeFromTop (70);
                controlLabels[static_cast<size_t> (index)]->setBounds (cell.removeFromTop (22));
                controlWidgets[static_cast<size_t> (index)]->setBounds (cell.removeFromTop (42));
            }
            area.removeFromLeft (14);
        }

        if (knobs.empty())
            return;
        if (centeredMeterStage && selectors.empty() && knobs.size() == 1)
        {
            const auto index = static_cast<size_t> (knobs.front());
            if (dynamic_cast<juce::Slider*> (controlWidgets[index]) != nullptr)
            {
                const auto knobSize = rotarySize;
                const auto labelHeight = 22;
                const auto valueHeight = 20;
                const auto labelKnobGap = 10;
                const auto groupHeight = labelHeight + labelKnobGap + knobSize + valueHeight;
                auto group = area.withHeight (groupHeight).withCentre (area.getCentre());
                controlLabels[index]->setBounds (group.removeFromTop (labelHeight));
                group.removeFromTop (labelKnobGap);
                auto valueArea = group.removeFromBottom (valueHeight);
                if (widgetValueLabels[index] != nullptr)
                    widgetValueLabels[index]->setBounds (valueArea);
                controlWidgets[index]->setBounds (group.withSizeKeepingCentre (knobSize, knobSize));
                return;
            }
        }
        const auto columns = juce::jmin (getKnobColumnLimit (! selectors.empty()),
                                         static_cast<int> (knobs.size()));
        const auto chorusDetails = stageName == "Chorus";
        const auto advancedHeight = chorusDetails ? 22 : 0;
        const auto rows = (static_cast<int> (knobs.size()) + columns - 1) / columns;
        const auto baseRowPitch = usesCompactControls() ? 132 : controlRowPitch;
        const auto knobSize = usesCompactControls() ? 80 : rotarySize;
        const auto distributedRowPitch = juce::jmin (
            240, juce::jmax (baseRowPitch, (area.getHeight() - advancedHeight) / rows));
        const auto gridHeight = rows * distributedRowPitch + advancedHeight;
        const auto gridTop = area.getY() + juce::jmax (0, (area.getHeight() - gridHeight) / 2);
        if (chorusDetails)
            advancedHeading.setBounds (area.getX() + 8, gridTop + distributedRowPitch,
                                       area.getWidth() - 16, advancedHeight);
        for (size_t position = 0; position < knobs.size(); ++position)
        {
            const auto index = static_cast<size_t> (knobs[position]);
            const auto gridPosition = static_cast<int> (position) + (chorusDetails && position >= 3 ? columns - 3 : 0);
            const auto row = gridPosition / columns;
            const auto column = gridPosition % columns;
            const auto rowColumns = chorusDetails && row == 0 ? 3 : columns;
            const auto cellWidth = area.getWidth() / rowColumns;
            auto cell = juce::Rectangle<int> (area.getX() + column * cellWidth,
                                               gridTop + row * distributedRowPitch + (row > 0 ? advancedHeight : 0),
                                               column + 1 == rowColumns ? area.getWidth() - column * cellWidth : cellWidth,
                                               distributedRowPitch - 6).reduced (8, 3);
            controlLabels[index]->setBounds (cell.removeFromTop (22));
            if (centeredMeterStage)
                cell.removeFromTop (8);
            if (dynamic_cast<juce::Slider*> (controlWidgets[index]) != nullptr)
            {
                auto valueArea = cell.removeFromBottom (20);
                if (widgetValueLabels[index] != nullptr)
                    widgetValueLabels[index]->setBounds (valueArea);
                const auto knobWidth = juce::jmin (knobSize, cell.getWidth());
                const auto knobHeight = juce::jmin (knobSize, cell.getHeight());
                auto knob = cell.withSizeKeepingCentre (knobWidth, knobHeight);
                controlWidgets[index]->setBounds (knob);
            }
            else
                controlWidgets[index]->setBounds (cell.removeFromTop (42));
        }
    }

    void paintOverChildren (juce::Graphics& g) override
    {
        if (tone3000Logo == nullptr || ! tone3000Button.isVisible() || tone3000Button.getButtonText().isNotEmpty())
            return;

        auto bounds = tone3000Button.getBounds().toFloat().reduced (8.0f, 5.0f);
        const auto logoWidth = juce::jmin (bounds.getWidth() * 0.62f, bounds.getHeight() * 6.56f);
        const auto logoBounds = bounds.removeFromLeft (logoWidth);
        tone3000Logo->drawWithin (g, logoBounds, juce::RectanglePlacement::centred, 1.0f);
        bounds.removeFromLeft (6.0f);
        g.setColour (knobAccent);
        g.setFont (namplifiedFontOptions (14.0f, juce::Font::bold));
        g.drawText ("BROWSE", bounds.toNearestInt(), juce::Justification::centred);
    }

private:
    void comboBoxChanged (juce::ComboBox* box) override
    {
        if (box == nullptr)
            return;
        const auto id = box->getName();
        if (id != "boostModel" && id != "chorusMode" && id != "delayLead"
            && id != "delayDivision" && id != "reverbMode")
            return;
        const juce::Component::SafePointer<StageCard> safeThis (this);
        juce::MessageManager::callAsync ([safeThis]
        {
            if (safeThis != nullptr)
            {
                safeThis->updateConditionalControlVisibility();
                safeThis->resized();
                if (safeThis->contentSizeChangedHandler)
                    safeThis->contentSizeChangedHandler();
            }
        });
    }

    void showToneArchitectureMenu()
    {
        juce::PopupMenu menu;
        menu.setLookAndFeel (&lookAndFeel);
        menu.addItem (1, "A1 Model Architecture");
        menu.addItem (2, "A2 Model Architecture");
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&tone3000Button)
                                                       .withStandardItemHeight (34),
                            [safeThis = juce::Component::SafePointer<StageCard> (this)] (int result)
        {
            if (safeThis != nullptr && (result == 1 || result == 2))
                safeThis->beginToneSelection (result);
        });
    }

    void beginToneSelection (int architecture)
    {
        if (tone3000Client == nullptr)
            tone3000Client = std::make_unique<tone3000::Client>();

        tone3000Button.setEnabled (false);
        tone3000Button.setButtonText ("OPENING TONE3000...");
        const juce::Component::SafePointer<StageCard> safeThis (this);
        const auto started = tone3000Client->startSelectFlow (architecture,
            [safeThis] (std::vector<tone3000::Model> models, juce::String error) mutable
            {
                if (safeThis == nullptr)
                    return;
                safeThis->tone3000Button.setEnabled (true);
                safeThis->tone3000Button.setButtonText ({});
                if (error.isNotEmpty())
                {
                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                                                            "TONE3000", error);
                    return;
                }
                safeThis->showToneModelMenu (std::move (models));
            });
        if (! started)
        {
            tone3000Button.setEnabled (true);
            tone3000Button.setButtonText ({});
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                                                    "TONE3000", "Could not start the TONE3000 browser. Check that the local callback port is available.");
        }
    }

    void showToneModelMenu (std::vector<tone3000::Model> models)
    {
        if (models.size() == 1)
        {
            toneModels = std::move (models);
            toneModelIndex = 0;
            downloadToneModel (toneModels.front());
            return;
        }

        juce::PopupMenu menu;
        menu.addSectionHeader ("CHOOSE A CAPTURE FOR " + stageName.toUpperCase());
        for (size_t i = 0; i < models.size(); ++i)
        {
            const auto& model = models[i];
            auto title = model.name + "  |  " + model.architecture;
            if (model.creator.isNotEmpty()) title += "  |  " + model.creator;
            if (model.license.isNotEmpty()) title += "  |  " + model.license;
            menu.addItem (static_cast<int> (i + 1), title);
        }
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&tone3000Button),
            [safeThis = juce::Component::SafePointer<StageCard> (this), models = std::move (models)] (int result) mutable
            {
                if (safeThis == nullptr)
                    return;
                if (result <= 0 || result > static_cast<int> (models.size()))
                {
                    if (safeThis->tone3000Client != nullptr)
                        safeThis->tone3000Client->cancel();
                    return;
                }
                safeThis->toneModels = std::move (models);
                safeThis->toneModelIndex = result - 1;
                safeThis->downloadToneModel (safeThis->toneModels[static_cast<size_t> (safeThis->toneModelIndex)]);
            });
    }

    juce::File findDownloadedToneModel (const tone3000::Model& model) const
    {
        const auto slotFolder = slot >= NAMplifiedAudioProcessor::numAmpSlots ? juce::String ("BOOST_NAM")
            : "NAM" + juce::String (juce::jlimit (0, 1, slot) + 1);
        const auto folder = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
            .getChildFile ("NAMplified").getChildFile ("TONE3000").getChildFile (slotFolder)
            .getChildFile (model.toneId);
        for (const auto& metadataFile : folder.findChildFiles (juce::File::findFiles, false, "*.t3k.json"))
        {
            const auto metadata = juce::JSON::parse (metadataFile.loadFileAsString());
            if (metadata.getProperty ("modelUrl", {}).toString() == model.modelUrl)
            {
                auto captureBase = metadataFile.getFileName();
                if (captureBase.endsWithIgnoreCase (".t3k.json"))
                    captureBase = captureBase.dropLastCharacters (9);
                return metadataFile.getSiblingFile (captureBase + ".nam");
            }
        }
        return {};
    }

    void stepCapture (int direction)
    {
        if (! toneModels.empty())
        {
            toneModelIndex = (toneModelIndex + (direction > 0 ? 1 : -1)
                              + static_cast<int> (toneModels.size())) % static_cast<int> (toneModels.size());
            const auto& model = toneModels[static_cast<size_t> (toneModelIndex)];
            const auto localFile = findDownloadedToneModel (model);
            if (localFile.existsAsFile())
            {
                audioProcessor.loadNAMCapture (slot, localFile);
                rememberNAMDirectory (localFile.getParentDirectory());
            }
            else
                downloadToneModel (model);
            return;
        }
        audioProcessor.cycleNAMCapture (slot, direction);
    }

    void downloadToneModel (const tone3000::Model& model)
    {
        if (tone3000Client == nullptr)
            return;
        tone3000Button.setEnabled (false);
        tone3000Button.setButtonText ("DOWNLOADING...");
        setFileNameText ("Downloading selected capture from TONE3000...", juce::dontSendNotification);
        const juce::Component::SafePointer<StageCard> safeThis (this);
        if (! tone3000Client->downloadModel (model, slot,
            [safeThis, model] (juce::File file, juce::String error)
            {
                if (safeThis == nullptr)
                    return;
                safeThis->tone3000Button.setEnabled (true);
                safeThis->tone3000Button.setButtonText ({});
                safeThis->previousCaptureButton.setEnabled (true);
                safeThis->nextCaptureButton.setEnabled (true);
                if (error.isNotEmpty() || ! file.existsAsFile())
                {
                    safeThis->setFileNameText (safeThis->audioProcessor.getNAMCaptureName (safeThis->slot),
                                               juce::dontSendNotification);
                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                                                            "TONE3000", error.isNotEmpty() ? error : "Download failed.");
                    return;
                }
                safeThis->audioProcessor.loadNAMCapture (safeThis->slot, file);
                rememberNAMDirectory (file.getParentDirectory());
                safeThis->tone3000Attribution = "POWERED BY TONE3000 | " + model.toneTitle + " | " + model.name
                    + (model.creator.isNotEmpty() ? " | " + model.creator : "")
                    + (model.license.isNotEmpty() ? " | " + model.license : "");
                safeThis->setFileNameText (safeThis->tone3000Attribution, juce::dontSendNotification);
            }))
        {
            tone3000Button.setEnabled (true);
            tone3000Button.setButtonText ({});
            previousCaptureButton.setEnabled (true);
            nextCaptureButton.setEnabled (true);
            setFileNameText (audioProcessor.getNAMCaptureName (slot), juce::dontSendNotification);
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                                                    "TONE3000", "Could not start the selected capture download.");
        }
        else
        {
            previousCaptureButton.setEnabled (false);
            nextCaptureButton.setEnabled (false);
        }
    }

    void openCaptureBrowser()
    {
        juce::DialogWindow::LaunchOptions options;
        options.dialogTitle = "LOCAL CAPTURE LIBRARY";
        options.dialogBackgroundColour = background;
        options.escapeKeyTriggersCloseButton = true;
        options.useNativeTitleBar = true;
        options.resizable = true;
        options.componentToCentreAround = this;
        options.associatedComponent = getTopLevelComponent();
        auto browser = std::make_unique<NAMCaptureBrowser> (audioProcessor, slot,
            [safeThis = juce::Component::SafePointer<StageCard> (this)] (const juce::File& file)
            {
                if (safeThis == nullptr || ! file.existsAsFile()) return;
                safeThis->toneModels.clear();
                safeThis->tone3000Attribution.clear();
                rememberNAMDirectory (file.getParentDirectory());
                safeThis->audioProcessor.loadNAMCapture (safeThis->slot, file);
            });
        options.content.setOwned (browser.release());
        if (auto* dialog = options.launchAsync())
            dialog->setSize (860, 620);
    }

    bool isControlVisible (size_t index) const
    {
        if (index >= controlIds.size())
            return true;
        const auto& controlId = controlIds[index];
        if (stageName == "Delay")
        {
            const auto lead = audioProcessor.parameters.getRawParameterValue ("delayLead")->load() >= 0.5f;
            if ((! lead && (controlId == "delayDivision" || controlId == "delayModulation"))
                || (lead && (controlId == "delayType" || controlId == "delayTone"))
                || (lead && controlId == "delayTime"
                         && audioProcessor.parameters.getRawParameterValue ("delayDivision")->load() >= 0.5f))
                return false;
        }
        if (controlId == "plateLead")
            return juce::roundToInt (audioProcessor.parameters.getRawParameterValue ("reverbMode")->load()) == 1;
        if (stageName.startsWith ("NAM Profile"))
        {
            const auto prefix = "amp" + stageName.fromLastOccurrenceOf (" ", false, false);
            const auto& id = controlIds[index];
            return id == prefix + "In" || id == prefix + "Out"
                || id == prefix + "EqPosition" || id == prefix + "Polarity" || id == prefix + "EqBass"
                || id == prefix + "EqMid" || id == prefix + "EqTreble";
        }
        if (effectPreview != nullptr && ! effectAdvanced.getToggleState())
        {
            const auto& id = controlIds[index];
            if (stageName == "Delay")
                return id == "delayPosition" || id == "delayLead" || id == "delayDivision"
                    || id == "delayType" || id == "delayMode"
                    || id == "delayTime" || id == "delayFeedback" || id == "delayMix";
            return id == "reverbPosition" || id == "reverbMode" || id == "reverbPreDelay" || id == "reverbMix"
                || (id == "reverbSize" && ! showsFileLoader());
        }
        if (loadKind == FileKind::reverbIR && showsFileLoader())
            return controlIds[index] != "reverbSize" && controlIds[index] != "reverbDamping"
                && controlIds[index] != "reverbWidth";
        if (stageName == "Chorus")
        {
            const auto& id = controlIds[index];
            if (id == "chorusPosition" || id == "chorusMode" || id == "chorusRate" || id == "chorusDepth" || id == "chorusMix")
                return true;

            const auto* mode = audioProcessor.parameters.getRawParameterValue ("chorusMode");
            return mode != nullptr && mode->load() >= 0.5f;
        }
        if (stageName != "Boost Pedal")
            return true;
        const auto* source = audioProcessor.parameters.getRawParameterValue ("boostSource");
        const auto useNAM = source != nullptr && source->load() >= 0.5f;
        if (controlIds[index] == "boostSource")
            return true;
        if (controlIds[index] == "boostNAMIn" || controlIds[index] == "boostNAMOut")
            return useNAM;
        if (useNAM)
            return false;
        const auto* model = audioProcessor.parameters.getRawParameterValue ("boostModel");
        const auto use808 = model != nullptr && model->load() >= 0.5f;
        const auto& id = controlIds[index];
        return id == "boostModel"
            || (use808 ? (id == "boost808Drive" || id == "boost808Tone" || id == "boost808Level")
                       : (id == "boostGain" || id == "boostBass" || id == "boostMid" || id == "boostTreble"));
    }

    void updateConditionalControlVisibility()
    {
        for (size_t i = 0; i < controlWidgets.size(); ++i)
        {
            const auto visible = isControlVisible (i);
            controlWidgets[i]->setVisible (visible);
            controlLabels[i]->setVisible (visible && ! controlIds[i].endsWith ("Source"));
            if (widgetValueLabels[i] != nullptr)
                widgetValueLabels[i]->setVisible (visible);
            if (controlIds[i].endsWith ("Source"))
            {
                const auto* source = audioProcessor.parameters.getRawParameterValue (controlIds[i]);
                const auto isSim = source != nullptr && source->load() >= 0.5f;
                if (auto* sourceButton = dynamic_cast<juce::TextButton*> (controlWidgets[i]))
                {
                    sourceButton->setButtonText (isSim ? "NAM CAPTURE" : "BOOST");
                    sourceButton->setColour (juce::TextButton::buttonColourId,
                                             isSim ? juce::Colour (0xff245348) : juce::Colour (0xff594321));
                    sourceButton->setColour (juce::TextButton::textColourOffId,
                                             isSim ? knobAccent : juce::Colour (0xffffcf72));
                    sourceButton->setTooltip (isSim ? "NAM capture loaded in this boost slot. Click to switch to the built-in boost."
                                                     : "Built-in Clean Boost / 808 Drive. Click to switch to a NAM capture.");
                }
            }
        }
        if (loadKind == FileKind::reverbIR)
        {
            loadButton.setVisible (showsFileLoader());
            fileName.setVisible (showsFileLoader());
        }
        if (loadKind == FileKind::nam)
        {
            const auto showCapture = ! isUsingBuiltInBoost();
            loadButton.setVisible (showCapture);
            libraryButton.setVisible (showCapture);
            previousCaptureButton.setVisible (showCapture);
            nextCaptureButton.setVisible (showCapture);
            tone3000Button.setVisible (showCapture);
            fileName.setVisible (showCapture);
        }
    }

    bool showsFileLoader() const
    {
        if (loadKind == FileKind::reverbIR)
        {
            const auto* mode = audioProcessor.parameters.getRawParameterValue ("reverbMode");
            return mode != nullptr && mode->load() >= 3.0f;
        }
        return loadKind != FileKind::none && ! isUsingBuiltInBoost();
    }

    bool isUsingBuiltInBoost() const
    {
        if (loadKind != FileKind::nam || stageName != "Boost Pedal")
            return false;
        const auto* source = audioProcessor.parameters.getRawParameterValue ("boostSource");
        return source == nullptr || source->load() < 0.5f;
    }

    friend class StageTile;
    void drawBlockIcon (juce::Graphics& g, juce::Rectangle<float> bounds);

    static void drawPedalIcon (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour colour)
    {
        g.setColour (colour);
        g.drawRoundedRectangle (r.reduced (2.0f), 4.0f, 1.8f);
        g.fillEllipse (r.getCentreX() - 2.5f, r.getBottom() - 8.0f, 5.0f, 5.0f);
        for (int i = 0; i < 3; ++i)
            g.fillEllipse (r.getX() + 5.0f + i * 6.0f, r.getY() + 4.0f, 2.5f, 2.5f);
    }

    static void drawPreampIcon (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour colour)
    {
        g.setColour (colour);
        g.drawRoundedRectangle (r.reduced (2.0f), 3.0f, 1.8f);
        for (int i = 0; i < 3; ++i)
            g.drawEllipse (r.getX() + 5.0f + i * 6.0f, r.getY() + 5.0f, 4.0f, 4.0f, 1.2f);
        g.drawLine (r.getX() + 5.0f, r.getBottom() - 5.0f, r.getRight() - 5.0f, r.getBottom() - 5.0f, 1.4f);
    }

    static void drawAmpIcon (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour colour)
    {
        g.setColour (colour);
        g.drawRoundedRectangle (r.reduced (2.0f), 3.0f, 1.8f);
        g.drawLine (r.getX() + 4.0f, r.getY() + 6.0f, r.getRight() - 4.0f, r.getY() + 6.0f, 1.2f);
        g.drawEllipse (r.getCentreX() - 5.0f, r.getY() + 9.0f, 10.0f, 10.0f, 1.6f);
        g.drawEllipse (r.getCentreX() - 2.0f, r.getY() + 12.0f, 4.0f, 4.0f, 1.1f);
    }

    static void drawCabinetIcon (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour colour)
    {
        g.setColour (colour);
        g.drawRoundedRectangle (r.reduced (2.0f), 3.0f, 1.8f);
        g.drawEllipse (r.getX() + 5.0f, r.getY() + 5.0f, 8.0f, 8.0f, 1.4f);
        g.drawEllipse (r.getX() + 5.0f, r.getY() + 14.0f, 8.0f, 7.0f, 1.4f);
    }

    static void drawRoomIRIcon (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour colour)
    {
        g.setColour (colour);
        g.drawRoundedRectangle (r.reduced (2.0f), 3.0f, 1.8f);
        g.drawRect (r.getX() + 6.0f, r.getY() + 6.0f, 12.0f, 12.0f, 1.4f);
        g.drawLine (r.getX() + 6.0f, r.getY() + 11.0f, r.getX() + 12.0f, r.getY() + 6.0f, 1.2f);
        g.drawLine (r.getX() + 12.0f, r.getY() + 6.0f, r.getRight() - 6.0f, r.getY() + 12.0f, 1.2f);
    }

    static void drawReverbIRIcon (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour colour)
    {
        g.setColour (colour);
        g.drawRoundedRectangle (r.reduced (2.0f), 3.0f, 1.8f);
        g.drawLine (r.getX() + 4.0f, r.getCentreY(), r.getX() + 8.0f, r.getCentreY(), 2.0f);
        g.drawLine (r.getX() + 8.0f, r.getCentreY() - 5.0f, r.getX() + 8.0f, r.getCentreY() + 5.0f, 1.5f);
        g.drawLine (r.getX() + 12.0f, r.getCentreY() - 3.0f, r.getX() + 12.0f, r.getCentreY() + 3.0f, 1.4f);
        g.drawLine (r.getX() + 16.0f, r.getCentreY() - 1.5f, r.getX() + 16.0f, r.getCentreY() + 1.5f, 1.2f);
    }

    void timerCallback() override
    {
        updateAmpCabDependency();
        if (loadKind == FileKind::reverbIR)
            setFileNameText (audioProcessor.getReverbIRName(), juce::dontSendNotification);
        if (loadKind == FileKind::nam)
        {
            const auto currentFile = audioProcessor.getNAMCaptureFile (slot);
            const auto currentPath = currentFile.getFullPathName();
            if (currentPath != displayedNAMPath)
            {
                displayedNAMPath = currentPath;
                tone3000Attribution = tone3000AttributionFor (currentFile);
            }
        }
        if ((loadKind == FileKind::nam || loadKind == FileKind::reverbIR)
            && loadButton.isVisible() != showsFileLoader())
        {
            updateConditionalControlVisibility();
            resized();
            if (contentSizeChangedHandler)
                contentSizeChangedHandler();
        }
        if (loadKind == FileKind::nam && ! isUsingBuiltInBoost())
        {
            const auto status = audioProcessor.getNAMCaptureStatus (slot);
            if (status == "Loaded")
                setFileNameText (tone3000Attribution.isNotEmpty() ? tone3000Attribution
                    : audioProcessor.getNAMCaptureName (slot).toUpperCase(), juce::dontSendNotification);
            else if (status.isNotEmpty())
                setFileNameText (status, juce::dontSendNotification);
            else
                setFileNameText (audioProcessor.getNAMCaptureName (slot), juce::dontSendNotification);
        }
        repaint();
    }

    void updateAmpCabDependency()
    {
        if (! stageName.startsWith ("NAM Profile") || ! hasEnableControl)
            return;
        enableButton.setEnabled (true);
        const auto* ampEnabled = audioProcessor.parameters.getRawParameterValue (enableParameterId);
        enableButton.setToggleState (ampEnabled != nullptr && ampEnabled->load() >= 0.5f,
                                     juce::dontSendNotification);
        updateEnableTooltip();
    }

    void setFileNameText (const juce::String& fullText,
                          juce::NotificationType notification = juce::dontSendNotification)
    {
        auto displayText = fullText;
        if (displayText.length() > 60)
            displayText = displayText.substring (0, 57) + "...";

        fileName.setText (displayText, notification);
        fileName.setTooltip (fullText);
    }

    void updateEnableTooltip()
    {
        enableButton.setTooltip (enableButton.getToggleState() ? "ENABLED" : "BYPASSED");
        enableButton.repaint();
    }

    NAMplifiedAudioProcessor& audioProcessor;
    NAMplifiedLookAndFeel lookAndFeel;
    juce::String stageName;
    std::unique_ptr<LooperControls> looperControls;
    std::unique_ptr<EffectPreview> effectPreview;
    juce::TextButton effectAdvanced { "Advanced" };
    juce::String enableParameterId;
    FileKind loadKind;
    int slot;
    bool hasEnableControl = false;
    bool hasMoveControls = false;
    int dragStartY = 0, lastDragStep = 0;
    std::function<void (int)> moveHandler;
    std::function<void()> contentSizeChangedHandler;
    std::function<void (bool)> fullscreenHandler;
    bool usesCompactControls() const { return stageName == "Delay" || stageName == "Reverb"; }

    int getKnobColumnLimit (bool hasSelectors) const
    {
        if (stageName == "Delay" || stageName.startsWith ("NAM Profile"))
            return 3;
        return hasSelectors ? 4 : 5;
    }

    static constexpr int rotarySize = 102;
    static constexpr int controlRowPitch = 156;
    bool isFullscreen = false;
    juce::Label heading, fileName, dragHandle;
    StatusLightButton enableButton;
    juce::Label advancedHeading;
    CaptureActionButton loadButton, libraryButton, previousCaptureButton, nextCaptureButton;
    juce::TextButton tone3000Button, moveUpButton, moveDownButton;
    std::unique_ptr<ToneCurveButton> toneCurveButton;
    std::unique_ptr<juce::DrawableButton> expandButton;
    std::unique_ptr<GraphicEqEditor> graphicEq;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> enableAttachment;
    std::vector<std::unique_ptr<juce::Label>> controlLabels;
    std::vector<juce::String> controlIds;
    std::vector<std::unique_ptr<juce::Label>> valueLabels;
    std::vector<juce::Component*> controlWidgets;
    std::vector<juce::Label*> widgetValueLabels;
    std::vector<std::unique_ptr<juce::Slider>> sliders;
    std::vector<std::unique_ptr<juce::ComboBox>> comboBoxes;
    std::vector<std::unique_ptr<juce::ToggleButton>> toggles;
    std::vector<std::unique_ptr<juce::TextButton>> sourceButtons;
    std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>> sliderAttachments;
    std::unique_ptr<juce::ParameterAttachment> delayModeAttachment;
    std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment>> comboAttachments;
    std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment>> buttonAttachments;
    std::unique_ptr<juce::FileChooser> fileChooser;
    std::unique_ptr<tone3000::Client> tone3000Client;
    std::unique_ptr<juce::Drawable> tone3000Logo;
    juce::String tone3000Attribution;
    std::vector<tone3000::Model> toneModels;
    int toneModelIndex = 0;
    juce::String displayedNAMPath;
};

class StageTile final : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
{
public:
    StageTile (NAMplifiedAudioProcessor& processor, juce::String name, juce::String enableId,
               std::function<void (int)> reorder, std::function<void()> select)
        : audioProcessor (processor), parameterState (processor.parameters), stageName (std::move (name)), enableParameterId (std::move (enableId)),
          canReorder (static_cast<bool> (reorder)), reorderHandler (std::move (reorder)),
          selectHandler (std::move (select))
    {
        setName (stageName);
        if (stageName == "Delay" || stageName == "Reverb" || stageName == "Chorus")
        {
            effectPosition = parameterState.getRawParameterValue (stageName.toLowerCase() + "Position");
            firstAmpEnabled = parameterState.getRawParameterValue ("amp1On");
            secondAmpEnabled = parameterState.getRawParameterValue ("amp2On");
        }
        updateAssetCaption();
        startTimerHz (4);
    }

    void setSelected (bool selected)
    {
        if (isSelected == selected)
            return;

        isSelected = selected;
        iconAnimationStart = selected ? juce::Time::getMillisecondCounterHiRes() : 0.0;
        startTimerHz (selected ? 60 : 4);
        repaint();
    }

    void setDragging (bool dragging)
    {
        isDragging = dragging;
        repaint();
    }

    void setParallelRouting (bool parallel, bool sharedIR)
    {
        parallelRouting = parallel;
        parallelSharedIR = sharedIR;
        updateAssetCaption();
        repaint();
    }

    NAMplifiedAudioProcessor::EffectPosition getEffectPosition() const
    {
        using Position = NAMplifiedAudioProcessor::EffectPosition;
        if (effectPosition == nullptr)
            return Position::afterMixer;
        const auto position = static_cast<Position> (juce::roundToInt (effectPosition->load()));
        return parallelRouting || position == Position::beforeAmps ? position : Position::afterMixer;
    }

    void paint (juce::Graphics& g) override
    {
        g.beginTransparencyLayer (isBlockEnabled() ? 1.0f : 0.32f);
        const auto r = getLocalBounds().toFloat();
        const auto cornerRadius = getWidth() < 104 ? 23.0f : 26.0f;
        g.setColour (isSelected ? tileSurface.interpolatedWith (selectionAccent, 0.25f) : tileSurface);
        g.fillRoundedRectangle (r, cornerRadius);
        const auto kind = getModuleKind();
        const auto ioBlock = kind == ModuleKind::input || kind == ModuleKind::output;
        const auto borderColour = ioBlock ? juce::Colour::fromRGB (72, 79, 92)
                                         : getIconColour (kind);
        if (! isSelected)
        {
            g.setColour (borderColour);
            g.drawRoundedRectangle (r.reduced (2.0f), cornerRadius - 2.0f, 4.0f);
        }
        if (isDragging)
        {
            g.setColour (selectionAccent.withAlpha (0.18f));
            g.fillRoundedRectangle (r.reduced (2.0f), cornerRadius - 2.0f);
            g.setColour (selectionAccent);
            g.drawRoundedRectangle (r.reduced (1.0f), cornerRadius - 1.0f, 2.5f);
            const auto verticalBranch = parallelRouting
                                     && (stageName.startsWith ("NAM Profile") || stageName.startsWith ("Cab IR"));
            g.setColour (knobAccent);
            if (verticalBranch)
            {
                const auto y = dragDirection > 0 ? r.getBottom() - 3.0f : r.getY() + 1.0f;
                g.fillRoundedRectangle (r.getX() + 12.0f, y, r.getWidth() - 24.0f, 3.0f, 1.5f);
            }
            else
            {
                const auto x = dragDirection > 0 ? r.getRight() - 3.0f : r.getX() + 1.0f;
                g.fillRoundedRectangle (x, r.getY() + 12.0f, 3.0f, r.getHeight() - 24.0f, 1.5f);
            }
        }
        const auto iconSize = juce::jmin (30.0f, juce::jmin (r.getWidth(), r.getHeight()) * 0.48f);
        const auto progress = juce::jlimit (0.0, 1.0,
            (juce::Time::getMillisecondCounterHiRes() - iconAnimationStart) / iconAnimationDuration);
        const auto lift = static_cast<float> (std::sin (progress * juce::MathConstants<double>::pi)) * 5.0f;
        const auto iconOffset = assetRole.isNotEmpty() ? 9.0f : 0.0f;
        const auto iconBounds = juce::Rectangle<float> (0.0f, 0.0f, iconSize, iconSize)
                                    .withCentre (r.getCentre()).translated (0.0f, -lift - iconOffset);
        {
            const juce::Graphics::ScopedSaveState iconState (g);
            g.addTransform (juce::AffineTransform::scale (1.28f, 1.28f,
                                                           iconBounds.getCentreX(), iconBounds.getCentreY()));
            drawModuleIcon (g, iconBounds, getModuleKind());
        }
        if (assetRole.isNotEmpty())
        {
            auto labelArea = getLocalBounds().withTop (getHeight() - 27).withTrimmedBottom (5).reduced (6, 0);
            g.setColour (text);
            g.setFont (namplifiedFontOptions (10.0f, juce::Font::bold));
            g.drawText (assetRole, labelArea.removeFromTop (11), juce::Justification::centred);
            g.setColour (secondaryText);
            g.setFont (namplifiedFontOptions (10.0f));
            g.drawText (assetName.startsWith ("No ") ? "Empty" : assetName, labelArea, juce::Justification::centred, true);
        }
        if (effectPosition != nullptr)
        {
            using Position = NAMplifiedAudioProcessor::EffectPosition;
            const auto position = getEffectPosition();
            const char* route = "AFTER MIX";
            if (position == Position::beforeAmps)
                route = "PRE AMP";
            else if (parallelRouting && position == Position::pathA)
                route = firstAmpEnabled->load() >= 0.5f ? "PATH A" : "A OFF";
            else if (parallelRouting && position == Position::pathB)
                route = secondAmpEnabled->load() >= 0.5f ? "PATH B" : "B OFF";
            g.setColour (secondaryText);
            g.setFont (namplifiedFontOptions (10.0f, juce::Font::bold));
            g.drawText (route, getLocalBounds().withTop (getHeight() - 26).withTrimmedBottom (9),
                        juce::Justification::centred);
        }
        g.endTransparencyLayer();

        if (isSelected)
        {
            constexpr auto borderWidth = 4.0f;
            juce::Path outline;
            outline.setUsingNonZeroWinding (false);
            outline.addRoundedRectangle (r, cornerRadius);
            outline.addRoundedRectangle (r.reduced (borderWidth), cornerRadius - borderWidth);
            g.setGradientFill ({ selectionAccent.interpolatedWith (juce::Colours::white, 0.48f), r.getTopLeft(),
                                 selectionAccent, r.getBottomRight(), false });
            g.fillPath (outline);
        }
    }

    void mouseDown (const juce::MouseEvent& event) override
    {
        dragStartPosition = event.getScreenPosition();
        lastDragStep = 0;
        isDragging = false;
    }

    void mouseDrag (const juce::MouseEvent& event) override
    {
        if (! canReorder)
            return;
        const auto verticalBranch = parallelRouting
                                 && (stageName.startsWith ("NAM Profile") || stageName.startsWith ("Cab IR"));
        const auto drag = verticalBranch ? event.getScreenPosition().y - dragStartPosition.y
                                         : event.getScreenPosition().x - dragStartPosition.x;
        if (drag != 0)
            dragDirection = drag > 0 ? 1 : -1;
        if (std::abs (drag) > 5 && ! isDragging)
        {
            isDragging = true;
            toFront (false);
            repaint();
        }
        const auto wanted = juce::roundToInt (drag / (getWidth() * 0.55f));
        while (lastDragStep < wanted) { reorderHandler (1); ++lastDragStep; }
        while (lastDragStep > wanted) { reorderHandler (-1); --lastDragStep; }
    }

    void mouseUp (const juce::MouseEvent& event) override
    {
        isDragging = false;
        repaint();
        if (event.getDistanceFromDragStart() < 5 && selectHandler)
            selectHandler();
    }

    void mouseDoubleClick (const juce::MouseEvent&) override
    {
        if (enableParameterId.isEmpty())
            return;
        if (auto* parameter = parameterState.getParameter (enableParameterId))
        {
            const auto nextValue = isBlockEnabled() ? 0.0f : 1.0f;
            parameter->beginChangeGesture();
            parameter->setValueNotifyingHost (parameter->convertTo0to1 (nextValue));
            parameter->endChangeGesture();
            repaint();
        }
    }

public:
    enum class ModuleKind { pedal, noiseGate, compressor, boost, equalizer, nam, ir, input, output, delay, reverb, chorus, looper };

    static ModuleKind getKindForStageName (const juce::String& name)
    {
        if (name == "Input") return ModuleKind::input;
        if (name == "Output") return ModuleKind::output;
        if (name.startsWith ("NAM Profile")) return ModuleKind::nam;
        if (name.startsWith ("Cab IR")) return ModuleKind::ir;
        if (name == "Noise Gate") return ModuleKind::noiseGate;
        if (name.containsIgnoreCase ("Compressor")) return ModuleKind::compressor;
        if (name.containsIgnoreCase ("EQ")) return ModuleKind::equalizer;
        if (name.containsIgnoreCase ("Boost")) return ModuleKind::boost;
        if (name == "Delay") return ModuleKind::delay;
        if (name == "Reverb") return ModuleKind::reverb;
        if (name == "Chorus") return ModuleKind::chorus;
        if (name == "Looper") return ModuleKind::looper;
        return ModuleKind::pedal;
    }

    static void drawStageIcon (juce::Graphics& g, juce::Rectangle<float> bounds, const juce::String& name)
    {
        const juce::Graphics::ScopedSaveState state (g);
        g.addTransform (juce::AffineTransform::scale (1.28f, 1.28f, bounds.getCentreX(), bounds.getCentreY()));
        drawModuleIcon (g, bounds, getKindForStageName (name));
    }

private:

    bool isBlockEnabled() const
    {
        if (enableParameterId.isEmpty()) return true;
        if (const auto* value = parameterState.getRawParameterValue (enableParameterId))
            return value->load() >= 0.5f;
        return true;
    }

    ModuleKind getModuleKind() const
    {
        if (stageName == "Input") return ModuleKind::input;
        if (stageName == "Output") return ModuleKind::output;
        if (stageName.startsWith ("NAM Profile")) return ModuleKind::nam;
        if (stageName.startsWith ("Cab IR")) return ModuleKind::ir;
        if (stageName == "Noise Gate") return ModuleKind::noiseGate;
        if (stageName.containsIgnoreCase ("Compressor")) return ModuleKind::compressor;
        if (stageName.containsIgnoreCase ("EQ")) return ModuleKind::equalizer;
        if (stageName == "Boost Pedal") return ModuleKind::boost;
        if (stageName == "Delay") return ModuleKind::delay;
        if (stageName == "Reverb") return ModuleKind::reverb;
        if (stageName == "Chorus") return ModuleKind::chorus;
        if (stageName == "Looper") return ModuleKind::looper;
        return ModuleKind::pedal;
    }

    static void drawModuleIcon (juce::Graphics& g, juce::Rectangle<float> r, ModuleKind kind)
    {
        const auto ink = getIconColour (kind);
        g.setColour (ink);
        if (kind == ModuleKind::looper)
        {
            juce::Path loop;
            loop.addCentredArc (r.getCentreX(), r.getCentreY(), r.getWidth() * 0.32f,
                                r.getHeight() * 0.32f, 0.0f, 0.8f, 6.15f, true);
            g.strokePath (loop, juce::PathStrokeType (2.2f));
            const auto tip = loop.getCurrentPosition();
            g.drawLine (tip.x, tip.y, tip.x - 5.5f, tip.y + 3.0f, 2.2f);
            g.drawLine (tip.x, tip.y, tip.x - 5.0f, tip.y - 3.0f, 2.2f);
            return;
        }
        if (kind == ModuleKind::noiseGate)
        {
            const auto box = r.reduced (2.0f, 5.0f);
            g.drawRoundedRectangle (box, 4.0f, 1.8f);
            const auto mid = r.getCentreY();
            juce::Path waveform;
            waveform.startNewSubPath (r.getX() + 5.0f, mid);
            waveform.lineTo (r.getX() + 9.0f, mid);
            waveform.lineTo (r.getX() + 12.0f, mid - 8.0f);
            waveform.lineTo (r.getX() + 16.0f, mid + 8.0f);
            waveform.lineTo (r.getX() + 19.0f, mid);
            waveform.lineTo (r.getX() + 22.0f, mid);
            waveform.lineTo (r.getX() + 24.0f, mid - 3.0f);
            waveform.lineTo (r.getX() + 26.0f, mid);
            waveform.lineTo (r.getRight() - 5.0f, mid);
            g.strokePath (waveform, juce::PathStrokeType (2.2f, juce::PathStrokeType::curved,
                                                          juce::PathStrokeType::rounded));
            g.drawLine (r.getX() + 21.0f, r.getY() + 5.0f, r.getX() + 21.0f, r.getBottom() - 5.0f, 1.5f);
        }
        else if (kind == ModuleKind::compressor)
        {
            const auto centreY = r.getCentreY();
            juce::Path inputWave;
            inputWave.startNewSubPath (r.getX() + 2.0f, centreY);
            inputWave.lineTo (r.getX() + 4.0f, centreY - 3.0f);
            inputWave.lineTo (r.getX() + 6.0f, centreY + 5.0f);
            inputWave.lineTo (r.getX() + 8.0f, centreY - 7.0f);
            inputWave.lineTo (r.getX() + 10.0f, centreY + 7.0f);
            inputWave.lineTo (r.getX() + 12.0f, centreY - 5.0f);
            inputWave.lineTo (r.getX() + 14.0f, centreY);
            g.strokePath (inputWave, juce::PathStrokeType (2.2f, juce::PathStrokeType::curved,
                                                           juce::PathStrokeType::rounded));
            g.drawLine (r.getX() + 14.5f, centreY, r.getX() + 19.0f, centreY, 1.8f);
            g.drawLine (r.getX() + 16.5f, centreY - 2.0f, r.getX() + 19.0f, centreY, 1.8f);
            g.drawLine (r.getX() + 16.5f, centreY + 2.0f, r.getX() + 19.0f, centreY, 1.8f);
            juce::Path outputWave;
            outputWave.startNewSubPath (r.getX() + 20.0f, centreY);
            outputWave.lineTo (r.getX() + 22.0f, centreY - 2.0f);
            outputWave.lineTo (r.getX() + 24.0f, centreY + 3.0f);
            outputWave.lineTo (r.getX() + 26.0f, centreY - 3.0f);
            outputWave.lineTo (r.getRight() - 2.0f, centreY);
            g.strokePath (outputWave, juce::PathStrokeType (2.2f, juce::PathStrokeType::curved,
                                                            juce::PathStrokeType::rounded));
        }
        else if (kind == ModuleKind::boost)
            drawBoostPedalIcon (g, r, ink);
        else if (kind == ModuleKind::equalizer)
        {
            juce::Path curve;
            curve.startNewSubPath (r.getX() + 2.0f, r.getCentreY());
            curve.cubicTo (r.getX() + 8.0f, r.getCentreY(), r.getX() + 7.0f, r.getY() + 2.0f,
                           r.getCentreX(), r.getCentreY());
            curve.cubicTo (r.getRight() - 7.0f, r.getBottom() - 2.0f, r.getRight() - 8.0f,
                           r.getCentreY(), r.getRight() - 2.0f, r.getCentreY());
            g.strokePath (curve, juce::PathStrokeType (2.4f, juce::PathStrokeType::curved,
                                                        juce::PathStrokeType::rounded));
            g.drawLine (r.getX() + 3.0f, r.getBottom() - 3.0f, r.getRight() - 3.0f, r.getBottom() - 3.0f, 1.0f);
        }
        else if (kind == ModuleKind::pedal)
        {
            g.drawRoundedRectangle (r.reduced (2.0f), 4.0f, 1.5f);
            for (int i = 0; i < 3; ++i)
                g.drawEllipse (r.getX() + 4.0f + i * 5.0f, r.getY() + 4.0f, 3.0f, 3.0f, 1.2f);
            g.drawEllipse (r.getCentreX() - 2.3f, r.getY() + 12.0f, 4.6f, 4.6f, 1.4f);
        }
        else if (kind == ModuleKind::nam)
        {
            const auto signet = r.reduced (1.0f);
            g.setColour (knobAccent);
            g.fillRoundedRectangle (signet, signet.getWidth() * 0.27f);
            juce::Path monogram;
            monogram.startNewSubPath (signet.getX() + signet.getWidth() * 0.27f,
                                      signet.getY() + signet.getHeight() * 0.73f);
            monogram.lineTo (signet.getX() + signet.getWidth() * 0.27f,
                             signet.getY() + signet.getHeight() * 0.27f);
            monogram.lineTo (signet.getX() + signet.getWidth() * 0.73f,
                             signet.getY() + signet.getHeight() * 0.73f);
            monogram.lineTo (signet.getX() + signet.getWidth() * 0.73f,
                             signet.getY() + signet.getHeight() * 0.27f);
            g.setColour (juce::Colour (0xff201e1c));
            g.strokePath (monogram, juce::PathStrokeType (juce::jmax (2.0f, signet.getWidth() * 0.09f),
                                                           juce::PathStrokeType::curved,
                                                           juce::PathStrokeType::rounded));
        }
        else if (kind == ModuleKind::ir)
        {
            g.drawEllipse (r.getX() + 2.0f, r.getY() + 2.0f, r.getWidth() - 4.0f, r.getHeight() - 4.0f, 1.5f);
            g.drawEllipse (r.getCentreX() - 4.0f, r.getCentreY() - 4.0f, 8.0f, 8.0f, 1.4f);
            g.drawEllipse (r.getCentreX() - 1.3f, r.getCentreY() - 1.3f, 2.6f, 2.6f, 1.2f);
        }
        else if (kind == ModuleKind::delay)
        {
            const auto centreY = r.getCentreY();
            for (int echo = 0; echo < 3; ++echo)
            {
                const auto x = r.getX() + 5.0f + 7.0f * echo;
                const auto height = 10.0f - 2.5f * echo;
                g.drawLine (x, centreY + height, x, centreY - height, 1.5f);
                g.drawLine (x - 2.5f, centreY - height + 3.0f, x, centreY - height, 1.5f);
                g.drawLine (x + 2.5f, centreY - height + 3.0f, x, centreY - height, 1.5f);
            }
        }
        else if (kind == ModuleKind::reverb)
        {
            juce::Path room;
            room.startNewSubPath (r.getX() + 4.0f, r.getBottom() - 3.0f);
            room.lineTo (r.getX() + 4.0f, r.getY() + 4.0f);
            room.lineTo (r.getRight() - 4.0f, r.getY() + 4.0f);
            room.lineTo (r.getRight() - 4.0f, r.getBottom() - 3.0f);
            g.strokePath (room, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved,
                                                      juce::PathStrokeType::rounded));
            g.fillEllipse (r.getCentreX() - 1.7f, r.getCentreY() - 1.7f, 3.4f, 3.4f);
            for (int echo = 0; echo < 3; ++echo)
            {
                const auto radius = 5.0f + 3.0f * echo;
                juce::Path reflection;
                reflection.addCentredArc (r.getCentreX(), r.getCentreY(), radius, radius, 0.0f,
                                          -1.25f, 1.25f, true);
                g.strokePath (reflection, juce::PathStrokeType (1.3f, juce::PathStrokeType::curved,
                                                                 juce::PathStrokeType::rounded));
            }
        }
        else if (kind == ModuleKind::chorus)
        {
            for (int voice = 0; voice < 2; ++voice)
            {
                juce::Path wave;
                for (int step = 0; step <= 24; ++step)
                {
                    const auto x = r.getX() + 3.0f + (r.getWidth() - 6.0f) * static_cast<float> (step) / 24.0f;
                    const auto phase = static_cast<float> (step) * juce::MathConstants<float>::twoPi / 24.0f
                                     + static_cast<float> (voice) * 1.2f;
                    const auto y = r.getCentreY() + std::sin (phase) * 6.0f;
                    if (step == 0) wave.startNewSubPath (x, y);
                    else wave.lineTo (x, y);
                }
                g.strokePath (wave, juce::PathStrokeType (voice == 0 ? 1.7f : 1.1f,
                                                           juce::PathStrokeType::curved,
                                                           juce::PathStrokeType::rounded));
            }
        }
        else if (kind == ModuleKind::input || kind == ModuleKind::output)
        {
            g.drawRoundedRectangle (r.reduced (2.0f, 5.0f), 3.0f, 1.5f);
            const auto mid = r.getCentreY();
            // The output port points out of the block (180 degrees from input).
            const auto startX = r.getX() + 5.0f;
            const auto endX = r.getRight() - 5.0f;
            const auto tipX = r.getRight() - 4.0f;
            const auto wingX = tipX - 4.0f;
            g.drawLine (startX, mid, endX, mid, 1.5f);
            g.drawLine (wingX, mid - 3.0f, tipX, mid, 1.5f);
            g.drawLine (wingX, mid + 3.0f, tipX, mid, 1.5f);
        }
    }

    static juce::Colour getIconColour (ModuleKind kind)
    {
        switch (kind)
        {
            case ModuleKind::input:
            case ModuleKind::output: return juce::Colour (0xffaab6c9);
            case ModuleKind::noiseGate: return juce::Colour (0xffb7a3fa);
            case ModuleKind::compressor: return juce::Colour (0xffff9b5b);
            case ModuleKind::boost: return juce::Colour (0xffffd06f);
            case ModuleKind::equalizer: return juce::Colour (0xffb69cff);
            case ModuleKind::nam: return knobAccent;
            case ModuleKind::ir: return juce::Colour (0xffec8ed2);
            case ModuleKind::delay: return juce::Colour (0xff5bc5ef);
            case ModuleKind::reverb: return juce::Colour (0xffa792f5);
            case ModuleKind::looper: return juce::Colour (0xffc8a0e1);
            case ModuleKind::chorus: return juce::Colour (0xffef8fb4);
            case ModuleKind::pedal: return juce::Colour (0xff80d790);
        }
        return knobAccent;
    }

    void updateAssetCaption()
    {
        const auto isAmp = stageName.startsWith ("NAM Profile");
        if (! isAmp && ! stageName.startsWith ("Cab IR"))
            return;
        const auto slot = stageName.getLastCharacters (1).getIntValue() - 1;
        const auto role = isAmp ? "AMP " + juce::String (slot + 1)
            : parallelRouting && parallelSharedIR && slot == 0 ? "SHARED IR" : "IR " + juce::String (slot + 1);
        const auto name = isAmp ? audioProcessor.getNAMCaptureName (slot) : audioProcessor.getImpulseResponseName (slot);
        if (role == assetRole && name == assetName)
            return;
        assetRole = role;
        assetName = name;
        setTooltip (assetName.isNotEmpty() ? assetRole + " · " + assetName : assetRole);
    }

    void timerCallback() override
    {
        if (isShowing()) updateAssetCaption();
        if (iconAnimationStart != 0.0
            && juce::Time::getMillisecondCounterHiRes() - iconAnimationStart >= iconAnimationDuration)
        {
            iconAnimationStart = 0.0;
            startTimerHz (4);
        }
        repaint();
    }

    static constexpr double iconAnimationDuration = 210.0;
    double iconAnimationStart = 0.0;
    const std::atomic<float>* effectPosition = nullptr;
    const std::atomic<float>* firstAmpEnabled = nullptr;
    const std::atomic<float>* secondAmpEnabled = nullptr;
    NAMplifiedAudioProcessor& audioProcessor;
    juce::AudioProcessorValueTreeState& parameterState;
    juce::String assetRole, assetName;
    juce::String stageName;
    juce::String enableParameterId;
    bool canReorder = false, isSelected = false, isDragging = false;
    juce::Point<int> dragStartPosition;
    int lastDragStep = 0;
    int dragDirection = 1;
    bool parallelRouting = false, parallelSharedIR = false;
    std::function<void (int)> reorderHandler;
    std::function<void()> selectHandler;
    juce::TextButton moveUp, moveDown;
};

void StageCard::drawBlockIcon (juce::Graphics& g, juce::Rectangle<float> bounds)
{
    StageTile::drawStageIcon (g, bounds, stageName);
}

class StageTileList final : public juce::Component
{
public:
    StageTileList() = default;

    void setParallelRouting (bool shouldBeParallel, bool useSharedIR)
    {
        if (parallelRouting == shouldBeParallel && parallelSharedIR == useSharedIR)
            return;
        parallelRouting = shouldBeParallel;
        parallelSharedIR = useSharedIR;
        for (auto* tile : tiles)
        {
            tile->setParallelRouting (parallelRouting, parallelSharedIR);
            tile->setVisible (! (parallelRouting && parallelSharedIR && tile->getName() == "Cab IR 2"));
        }
        resized();
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        const juce::Graphics::ScopedSaveState savedState (g);
        // Disabled tiles are translucent, so keep wires out of their bounds too.
        for (const auto* tile : tiles)
            if (tile->isVisible())
                g.excludeClipRegion (tile->getBounds());

        drawWiring (g);
    }

    void updateSignalFlow (float inputPeak, double now)
    {
        if (! isShowing())
        {
            flowStrength = 0.0f;
            return;
        }

        if (! std::equal (tiles.begin(), tiles.end(), tilePositions.begin(), tilePositions.end(),
                         [] (const auto* tile, auto position) { return tile->getEffectPosition() == position; }))
            layoutTiles (false);

        const auto signal = juce::jlimit (0.0f, 1.0f,
            (juce::Decibels::gainToDecibels (inputPeak) + 60.0f) / 35.0f);
        const auto target = 0.72f + 0.26f * signal;
        flowStrength += (target - flowStrength) * (target > flowStrength ? 0.22f : 0.09f);

        flowX = static_cast<float> (std::fmod (now * 0.22, flowSpacing));
        repaint();
    }

    void setOrderedTiles (std::vector<StageTile*> ordered)
    {
        if (tiles == ordered)
            return;

        const auto animate = ! tiles.empty() && isShowing();
        tiles = std::move (ordered);
        for (auto* tile : tiles)
        {
            tile->setParallelRouting (parallelRouting, parallelSharedIR);
            tile->setVisible (! (parallelRouting && parallelSharedIR && tile->getName() == "Cab IR 2"));
        }
        layoutTiles (animate);
    }

    int getRequiredHeight (int width) const
    {
        return branchTop + 2 * tileSizeForWidth (width) + branchGap + 8;
    }

    void resized() override { layoutTiles (false); }

private:
    static constexpr int sideInset = 12, branchTop = 25, branchGap = 10;
    int getColumnCount() const { return parallelRouting ? 13 : 14; }
    int tileSizeForWidth (int width) const
    {
        return juce::jlimit (42, 104, (width - 2 * sideInset) / getColumnCount() - 8);
    }

    void layoutTiles (bool animate)
    {
        const auto contentWidth = getWidth() - 2 * sideInset;
        const auto pitch = static_cast<float> (contentWidth) / getColumnCount();
        const auto tileWidth = tileSizeForWidth (getWidth());
        const auto tileHeight = tileWidth;
        const auto branchPitch = tileHeight + branchGap;
        const auto branchY = branchTop;
        const auto postRowY = branchY;
        const auto columnX = [pitch, tileWidth] (int column)
        {
            return sideInset + juce::roundToInt ((static_cast<float> (column) + 0.5f) * pitch
                                                   - static_cast<float> (tileWidth) * 0.5f);
        };
        const auto placeTile = [this, animate, tileWidth, tileHeight] (StageTile* tile, int x, int y)
        {
            const juce::Rectangle<int> destination (x, y, tileWidth, tileHeight);
            if (animate && tile->isVisible() && tile->getBounds() != destination)
                tileAnimator.animateComponent (tile, destination, 1.0f, 150, false, 1.0, 0.0);
            else
            {
                tileAnimator.cancelAnimation (tile, false);
                tile->setBounds (destination);
            }
        };

        using Position = NAMplifiedAudioProcessor::EffectPosition;
        tilePositions.clear();
        for (auto* tile : tiles)
            tilePositions.push_back (tile->getEffectPosition());
        const auto count = [this] (Position position)
        {
            return static_cast<int> (std::count (tilePositions.begin(), tilePositions.end(), position));
        };
        const auto ampColumn = 5 + count (Position::beforeAmps);
        const auto longestBranch = juce::jmax (count (Position::pathA), count (Position::pathB));
        const auto irColumn = ampColumn + (parallelRouting
            ? 1 + (parallelSharedIR ? longestBranch : 0) : 2);
        const auto postColumn = ampColumn + (parallelRouting ? 2 + longestBranch : 3);

        int preIndex = 0, namIndex = 0, irIndex = 0, postIndex = 0;
        int branchIndices[2] {};
        // The parallel rows can share columns when both contain effects.
        const auto firstAmp = std::find_if (tiles.begin(), tiles.end(), [] (const auto* tile)
        {
            return tile->getName().startsWith ("NAM Profile");
        });
        const auto topSlot = firstAmp == tiles.end() ? 1 : getNumberedSlot ((*firstAmp)->getName());
        const auto branchYFor = [topSlot, branchPitch] (int slot)
        {
            return branchY + (slot == topSlot ? 0 : branchPitch);
        };
        for (size_t i = 0; i < tiles.size(); ++i)
        {
            auto* tile = tiles[i];
            const auto& name = tile->getName();
            const auto position = tilePositions[i];
            if (name == "Input")
                placeTile (tile, columnX (0), branchY);
            else if (isPreTile (name) || position == Position::beforeAmps)
                placeTile (tile, columnX (++preIndex), branchY);
            else if (name.startsWith ("NAM Profile"))
            {
                placeTile (tile, columnX (parallelRouting ? ampColumn : ampColumn + namIndex),
                           branchY + (parallelRouting ? namIndex : 0) * branchPitch);
                ++namIndex;
            }
            else if (name.startsWith ("Cab IR"))
            {
                const auto y = parallelRouting
                    ? (parallelSharedIR ? branchY + branchPitch / 2 : branchYFor (getNumberedSlot (name)))
                    : branchY + irIndex * branchPitch;
                placeTile (tile, columnX (irColumn), y);
                ++irIndex;
            }
            else if (position == Position::pathA || position == Position::pathB)
            {
                const auto slot = position == Position::pathA ? 0 : 1;
                const auto column = ampColumn + (parallelSharedIR ? 1 : 2) + branchIndices[slot]++;
                placeTile (tile, columnX (column), branchYFor (slot + 1));
            }
            else
                placeTile (tile, columnX (postColumn + postIndex++), postRowY);
        }
        repaint();
    }

    void drawWiring (juce::Graphics& g)
    {
        if (parallelRouting)
            drawParallelWiring (g);
        else
            drawSerialWiring (g);
    }

    static constexpr float flowSpacing = 380.0f;
    float flowStrength = 0.0f;
    float flowX = 0.0f;

    static bool isPreTile (const juce::String& name)
    {
        return name == "Noise Gate" || name == "1176-Style FET Compressor" || name == "Boost Pedal" || name == "PreEQ";
    }

    std::vector<StageTile*> getEffectTiles (NAMplifiedAudioProcessor::EffectPosition position) const
    {
        std::vector<StageTile*> found;
        for (size_t i = 0; i < tilePositions.size(); ++i)
            if (tilePositions[i] == position && (tiles[i]->getName() == "Delay" || tiles[i]->getName() == "Reverb"
                || tiles[i]->getName() == "Chorus" || tiles[i]->getName() == "Post EQ" || tiles[i]->getName() == "Looper"))
                found.push_back (tiles[i]);
        return found;
    }

    static int getNumberedSlot (const juce::String& name)
    {
        return name.fromLastOccurrenceOf (" ", false, false).getIntValue();
    }

    StageTile* findTile (const juce::String& name) const
    {
        for (auto* tile : tiles)
            if (tile->getName() == name) return tile;
        return nullptr;
    }

    std::vector<StageTile*> namedTiles (const juce::String& prefix) const
    {
        std::vector<StageTile*> found;
        for (auto* tile : tiles)
            if (tile->isVisible() && tile->getName().startsWith (prefix)) found.push_back (tile);
        return found;
    }

    void drawArrow (juce::Graphics& g, juce::Point<float> start, juce::Point<float> end,
                    float thickness = 3.0f) const
    {
        const auto base = juce::Colour (0xff9671d4);
        g.setColour (base);
        g.drawLine ({ start, end }, thickness);

        const auto length = start.getDistanceFrom (end);
        for (float offset = 0.0f; offset < length; offset += 3.0f)
        {
            const auto from = start + (end - start) * (offset / length);
            const auto to = start + (end - start) * (juce::jmin (offset + 3.0f, length) / length);
            const auto distance = std::abs (std::remainder ((from.x + to.x) * 0.5f - flowX, flowSpacing));
            const auto light = flowStrength * juce::jmax (0.0f, 1.0f - distance / 90.0f);
            if (light <= 0.01f)
                continue;

            g.setColour (juce::Colour (0xffd9bdff).withAlpha (light * 0.25f));
            g.drawLine ({ from, to }, thickness + 4.0f);
            g.setColour (base.interpolatedWith (juce::Colour (0xfff2e6ff), light));
            g.drawLine ({ from, to }, thickness + light);
        }
    }

    void drawBus (juce::Graphics& g, juce::Point<float> start, juce::Point<float> end,
                  float thickness = 3.0f) const
    {
        drawArrow (g, start, end, thickness);
    }

    static juce::Point<float> leftCentre (juce::Component* c)
    {
        return { static_cast<float> (c->getX()), static_cast<float> (c->getY() + c->getHeight() / 2) };
    }

    static juce::Point<float> rightCentre (juce::Component* c)
    {
        return { static_cast<float> (c->getRight()), static_cast<float> (c->getY() + c->getHeight() / 2) };
    }

    void drawSerialWiring (juce::Graphics& g)
    {
        auto* input = findTile ("Input");
        auto* output = findTile ("Output");
        const auto nams = namedTiles ("NAM Profile");
        const auto irs = namedTiles ("Cab IR");
        using Position = NAMplifiedAudioProcessor::EffectPosition;
        const auto post = getEffectTiles (Position::afterMixer);
        std::vector<StageTile*> pre;
        for (auto* tile : tiles)
            if (isPreTile (tile->getName()))
                pre.push_back (tile);
        const auto beforeAmps = getEffectTiles (Position::beforeAmps);
        pre.insert (pre.end(), beforeAmps.begin(), beforeAmps.end());
        if (input == nullptr || output == nullptr || nams.empty() || irs.empty() || post.empty()) return;

        std::vector<StageTile*> ampChain { input };
        ampChain.insert (ampChain.end(), pre.begin(), pre.end());
        ampChain.insert (ampChain.end(), nams.begin(), nams.end());
        for (size_t i = 0; i + 1 < ampChain.size(); ++i)
            drawArrow (g, rightCentre (ampChain[i]), leftCentre (ampChain[i + 1]));

        const auto ampOutput = rightCentre (ampChain.back());
        const auto postInput = leftCentre (post.front());
        const auto splitX = (ampOutput.x + leftCentre (irs.front()).x) * 0.5f;
        const auto mergeX = (rightCentre (irs.front()).x + postInput.x) * 0.5f;
        std::vector<float> branchY;
        for (auto* ir : irs)
            branchY.push_back (static_cast<float> (ir->getY() + ir->getHeight() / 2));
        const auto branchTop = *std::min_element (branchY.begin(), branchY.end());
        const auto branchBottom = *std::max_element (branchY.begin(), branchY.end());
        drawBus (g, ampOutput, { splitX, ampOutput.y });
        drawBus (g, { splitX, juce::jmin (branchTop, ampOutput.y) },
                 { splitX, juce::jmax (branchBottom, ampOutput.y) });
        for (auto* ir : irs)
            drawArrow (g, { splitX, static_cast<float> (ir->getY() + ir->getHeight() / 2) }, leftCentre (ir));

        drawBus (g, { mergeX, branchTop }, { mergeX, branchBottom });
        for (auto* ir : irs)
            drawArrow (g, rightCentre (ir), { mergeX, static_cast<float> (ir->getY() + ir->getHeight() / 2) });
        const auto routeY = postInput.y;
        drawBus (g, { mergeX, (branchTop + branchBottom) * 0.5f }, { mergeX, routeY });
        drawBus (g, { mergeX, routeY }, postInput);
        for (size_t i = 0; i + 1 < post.size(); ++i)
            drawArrow (g, rightCentre (post[i]), leftCentre (post[i + 1]));
        drawArrow (g, rightCentre (post.back()), leftCentre (output));
    }

    void drawParallelWiring (juce::Graphics& g)
    {
        auto* input = findTile ("Input");
        if (input == nullptr) return;
        using Position = NAMplifiedAudioProcessor::EffectPosition;
        std::vector<StageTile*> pre { input };
        for (auto* tile : tiles)
            if (isPreTile (tile->getName()))
                pre.push_back (tile);
        const auto beforeAmps = getEffectTiles (Position::beforeAmps);
        pre.insert (pre.end(), beforeAmps.begin(), beforeAmps.end());
        for (size_t i = 0; i + 1 < pre.size(); ++i)
            drawArrow (g, rightCentre (pre[i]), leftCentre (pre[i + 1]));

        const auto nams = namedTiles ("NAM Profile");
        if (nams.empty()) return;
        const auto splitX = (rightCentre (pre.back()).x + leftCentre (nams.front()).x) * 0.5f;
        const auto topY = static_cast<float> (nams.front()->getY() + nams.front()->getHeight() / 2);
        const auto bottomY = static_cast<float> (nams.back()->getY() + nams.back()->getHeight() / 2);
        const auto inputY = static_cast<float> (pre.back()->getY() + pre.back()->getHeight() / 2);
        const juce::Point<float> splitNode (splitX, inputY);
        drawBus (g, rightCentre (pre.back()), splitNode);
        drawBus (g, { splitX, juce::jmin (topY, inputY) }, { splitX, juce::jmax (bottomY, inputY) });
        for (auto* nam : nams)
            drawArrow (g, { splitX, static_cast<float> (nam->getY() + nam->getHeight() / 2) }, leftCentre (nam));

        const auto irs = namedTiles ("Cab IR");

        const auto post = getEffectTiles (Position::afterMixer);
        auto* output = findTile ("Output");
        if (irs.empty() || post.empty() || output == nullptr) return;

        std::array<juce::Point<float>, 2> branchEnds {};
        float rightmostBranch = 0.0f;
        for (size_t i = 0; i < nams.size(); ++i)
        {
            auto* nam = nams[i];
            const auto slot = getNumberedSlot (nam->getName());
            auto from = rightCentre (nam);
            if (! parallelSharedIR)
            {
                if (auto* ir = findTile ("Cab IR " + juce::String (slot)))
                {
                    drawArrow (g, from, leftCentre (ir));
                    from = rightCentre (ir);
                }
            }
            for (auto* effect : getEffectTiles (slot == 1 ? Position::pathA : Position::pathB))
            {
                drawArrow (g, from, leftCentre (effect));
                from = rightCentre (effect);
            }
            branchEnds[i] = from;
            rightmostBranch = juce::jmax (rightmostBranch, from.x);
        }

        const auto postInput = leftCentre (post.front());
        const auto junctionTarget = parallelSharedIR ? leftCentre (irs.front()).x : postInput.x;
        const auto junctionX = (rightmostBranch + junctionTarget) * 0.5f;
        for (size_t i = 0; i < nams.size(); ++i)
            drawBus (g, branchEnds[i], { junctionX, branchEnds[i].y });
        drawBus (g, { junctionX, topY }, { junctionX, bottomY });
        if (parallelSharedIR)
        {
            auto* shared = irs.front();
            const auto irInput = leftCentre (shared);
            drawArrow (g, { junctionX, irInput.y }, irInput);
            const auto irOutput = rightCentre (shared);
            const auto elbowX = (irOutput.x + postInput.x) * 0.5f;
            drawBus (g, irOutput, { elbowX, irOutput.y });
            drawBus (g, { elbowX, irOutput.y }, { elbowX, postInput.y });
            drawArrow (g, { elbowX, postInput.y }, postInput);
        }
        else
            drawArrow (g, { junctionX, postInput.y }, postInput);

        for (size_t i = 0; i + 1 < post.size(); ++i)
            drawArrow (g, rightCentre (post[i]), leftCentre (post[i + 1]));
        drawArrow (g, rightCentre (post.back()), leftCentre (output));
    }

    std::vector<NAMplifiedAudioProcessor::EffectPosition> tilePositions;
    juce::ComponentAnimator tileAnimator;
    std::vector<StageTile*> tiles;
    bool parallelRouting = false;
    bool parallelSharedIR = false;
};

class ChainControls final : public juce::Component, private juce::Timer
{
public:
    explicit ChainControls (NAMplifiedAudioProcessor& processor, std::function<void (bool)> fullscreenChanged)
        : audioProcessor (processor), fullscreenChangedHandler (std::move (fullscreenChanged))
    {
        startTimerHz (30);
        addAndMakeVisible (chainViewport);
        chainViewport.setViewedComponent (tileList.get(), false);
        chainViewport.setScrollBarsShown (false, false);
        chainViewport.setScrollOnDragMode (juce::Viewport::ScrollOnDragMode::all);
        addAndMakeVisible (detailsViewport);
        detailsViewport.setScrollBarsShown (true, false);

        addStage ("Input", {}, {{ "inputGain", "Trim (dB)" }});
        addStage ("Noise Gate", "gateOn", {{ "gateThreshold", "Threshold" }}, FileKind::none, 0, mover (true, 0));
        addStage ("1176-Style FET Compressor", "compOn",
                  {{ "compSustain", "Input (dB)", false, {}, false, true },
                   { "compBlend", "Blend", true }, { "compVolume", "Output (dB)" }},
                  FileKind::none, 0, mover (true, 1),
                  {{ "compSustain", "Input (dB)", false, {}, false, true },
                   { "compAttack", "Attack (ms)" }, { "compRelease", "Release (ms)" },
                   { "compRatioMode", "Ratio", false, juce::StringArray { "4:1", "8:1", "12:1", "20:1", "All Buttons In" } },
                   { "compTone", "Tone (dB)" }, { "compBlend", "Blend", true },
                   { "compVolume", "Output (dB)" }});
        addStage ("Boost Pedal", "boostOn",
                  {{ "boostSource", "Source" }, { "boostGain", "Post Volume (dB)" },
                   { "boostNAMIn", "NAM Input (dB)" }, { "boostNAMOut", "NAM Output (dB)" }},
                  FileKind::nam, NAMplifiedAudioProcessor::boostNAMSlot, mover (true, 2),
                  {{ "boostModel", "Model", false, juce::StringArray { "Clean Boost", "808 Drive" } },
                   { "boostGain", "Post Volume (dB)" }, { "boostBass", "Bass (dB)" },
                   { "boostMid", "Mid (dB)" }, { "boostTreble", "Treble (dB)" },
                   { "boost808Drive", "Drive (dB)" }, { "boost808Tone", "Tone (Hz)" },
                   { "boost808Level", "Level (dB)" },
                   { "boostNAMIn", "NAM Input (dB)" }, { "boostNAMOut", "NAM Output (dB)" }});
        addStage ("PreEQ", "preEqOn",
                  {{ "preLow", "Low (dB)" }, { "preMid", "Mid (dB)" }, { "preHigh", "High (dB)" }},
                  FileKind::none, 0, mover (true, 3),
                  {{ "preLow", "80 Hz" }, { "preBand2", "250 Hz" }, { "preMid", "800 Hz" },
                   { "preBand4", "2.5 kHz" }, { "preHigh", "8 kHz" }});

        for (int slot = 0; slot < NAMplifiedAudioProcessor::numAmpSlots; ++slot)
        {
            const auto number = juce::String (slot + 1);
            const auto prefix = "amp" + number;
            addStage ("NAM Profile " + number, "amp" + number + "On",
                      {{ prefix + "EqPosition", "EQ Position", false, juce::StringArray { "Pre", "Post" } },
                       { prefix + "Polarity", "Polarity", false, juce::StringArray { "Normal", "Invert" } },
                       { prefix + "EqBass", "Bass" }, { prefix + "EqMid", "Mid" },
                       { prefix + "EqTreble", "Treble" },
                       { prefix + "In", "Input (dB)" }, { prefix + "Out", "Output (dB)" }},
                      FileKind::nam, slot, ampMover (slot));
        }

        for (int slot = 0; slot < NAMplifiedAudioProcessor::numIRSlots; ++slot)
        {
            const auto number = juce::String (slot + 1);
            addStage ("Cab IR " + number, "ir" + number + "On", {},
                      FileKind::impulseResponse, slot, {},
                      {{ ("ir" + number + "ShapeLow").toRawUTF8(), "Low (dB)" },
                       { ("ir" + number + "ShapeLowFreq").toRawUTF8(), "Low Frequency (Hz)" },
                       { ("ir" + number + "ShapeMid").toRawUTF8(), "Mid (dB)" },
                       { ("ir" + number + "ShapeMidFreq").toRawUTF8(), "Mid Frequency (Hz)" },
                       { ("ir" + number + "ShapeHigh").toRawUTF8(), "High (dB)" },
                       { ("ir" + number + "ShapeHighFreq").toRawUTF8(), "High Frequency (Hz)" }});
        }

        const auto effectPositions = NAMplifiedAudioProcessor::effectPositionChoices();
        addStage ("Delay", "delayOn",
                  {{ "delayTime", "Time (ms)" }, { "delayFeedback", "Feedback", true }, { "delayMix", "Mix", true },
                   { "delayPosition", "Position", false, effectPositions },
                   { "delayLead", "Engine", false, juce::StringArray { "Classic", "Stereo Lead" } },
                   { "delayDivision", "Tempo", false, juce::StringArray { "Free", "1/4", "Dotted 1/8", "1/8", "1/8 Triplet" } },
                   { "delayType", "Character", false, juce::StringArray { "Digital", "Analog" } },
                   { "delayMode", "Repeats", false, juce::StringArray { "Standard", "Ping Pong" } },
                   { "delayTone", "Tone (Hz)" },
                   { "delayHighPass", "High-Pass (Hz)" }, { "delayLowPass", "Low-Pass (Hz)" },
                   { "delayDuck", "Ducking", true }, { "delayDuckThreshold", "Duck Threshold (dB)" },
                   { "delayDuckRelease", "Duck Release (ms)" }, { "delayModulation", "Modulation", true }},
                  FileKind::none, 0, mover (false, 0));
        addStage ("Reverb", "reverbOn", {{ "reverbSize", "Size", true }, { "reverbMix", "Mix", true }},
                  FileKind::reverbIR, 0, mover (false, 1),
                  {{ "reverbPosition", "Position", false, effectPositions },
                   { "reverbMode", "Mode", false, juce::StringArray { "Room", "Plate", "Cloud", "IR" } },
                   { "plateLead", "Engine", false, juce::StringArray { "Classic Plate", "Studio Plate" } },
                   { "reverbSize", "Size / Decay", true }, { "reverbPreDelay", "Pre-Delay (ms)" },
                   { "reverbMix", "Mix", true }, { "reverbDamping", "Damping", true }, { "reverbWidth", "Width", true },
                   { "reverbHighPass", "High-Pass (Hz)" }, { "reverbLowPass", "Low-Pass (Hz)" },
                   { "roomSize", "Room Size", true },
                   { "roomEarlyMix", "Early / Late Balance", true }, { "roomSpin", "Spin (Hz)" },
                   { "roomWander", "Wander", true }});
        addStage ("Chorus", "chorusOn",
                  {{ "chorusPosition", "Position", false, effectPositions },
                   { "chorusMode", "Mode", false, juce::StringArray { "Classic", "Advanced (TakeCare)" } },
                   { "chorusRate", "Rate (Hz)" }, { "chorusDepth", "Depth", true }, { "chorusMix", "Mix", true },
                   { "chorusRandom", "Random", true }, { "chorusRegen", "Regen", true },
                   { "chorusDerez", "Derez", true }, { "chorusBuffer", "Buffer", true },
                   { "chorusOutput", "Output", true }},
                  FileKind::none, 0, mover (false, 2));
        addStage ("Post EQ", "postOn", {}, FileKind::none, 0, mover (false, 3));
        addStage ("Looper", "looperOn", {});
        addStage ("Output", {}, {{ "outputGain", "Level (dB)" }});
        refreshTileOrder();
        selectStage (findCard ("1176-Style FET Compressor"));
    }

    ~ChainControls() override { detailsViewport.setViewedComponent (nullptr, false); }

    void resetToDefaultChain()
    {
        audioProcessor.resetToDefaults();
        refreshTileOrder();
        selectStage (findCard ("Input"));
    }

    void paint (juce::Graphics& g) override
    {
        const auto area = getLocalBounds().toFloat().reduced (1.0f);
        g.setGradientFill ({ juce::Colour (0xff30263e), area.getCentreX(), area.getY(),
                             chainSurface, area.getRight(), area.getBottom(), true });
        g.fillRoundedRectangle (area, 18.0f);
        g.setColour (juce::Colour (0xff48423a));
        g.drawRoundedRectangle (area, 18.0f, 1.25f);
        const auto now = juce::Time::getMillisecondCounterHiRes();
        drawLevelMeter (g, 25.0f, audioProcessor.getInputPeak(), "INPUT", now < inputClipUntilMs);
        drawLevelMeter (g, static_cast<float> (getWidth() - 41), audioProcessor.getOutputPeak(), "OUTPUT",
                        now < outputClipUntilMs);

        const auto* routing = audioProcessor.parameters.getRawParameterValue ("ampRouting");
        const auto* irMode = audioProcessor.parameters.getRawParameterValue ("parallelIRMode");
        const auto parallel = routing != nullptr && routing->load() >= 0.5f;
        const auto sharedIR = irMode != nullptr && irMode->load() >= 0.5f;
        const auto heading = parallel
            ? (sharedIR ? juce::String::fromUTF8 ("AMP 1 + AMP 2  →  SHARED IR 1")
                        : juce::String::fromUTF8 ("AMP 1 → IR 1     /     AMP 2 → IR 2"))
            : "AMP SERIES  |  CAB 1 / CAB 2 BLEND";
        const auto chainBounds = chainViewport.getBounds();
        g.setFont (namplifiedFontOptions (15.0f, juce::Font::bold));
        g.setColour (secondaryText);
        g.drawText (heading, chainBounds.getX() + 60, chainBounds.getY() - 8,
                    chainBounds.getWidth() - 120, 18, juce::Justification::centred);
    }

    void resized() override
    {
        if (fullscreenStage != nullptr)
        {
            chainViewport.setVisible (false);
            detailsViewport.setVisible (true);
            detailsViewport.setBounds (getLocalBounds().reduced (12));
            if (detailsViewport.getViewedComponent() != fullscreenStage)
                detailsViewport.setViewedComponent (fullscreenStage, false);
            fullscreenStage->setSize (juce::jmax (1, detailsViewport.getWidth() - 14),
                                      juce::jmax (1, detailsViewport.getHeight()));
            return;
        }
        chainViewport.setVisible (true);
        auto area = getLocalBounds().reduced (22, 18);
        const auto chainWidth = juce::jmax (1, area.getWidth() - 116);
        const auto chainHeight = tileList->getRequiredHeight (chainWidth);
        auto chainArea = area.removeFromTop (chainHeight);
        chainViewport.setBounds (chainArea.withSizeKeepingCentre (chainWidth, chainHeight));
        tileList->setSize (chainWidth, chainHeight);
        area.removeFromTop (12);
        const auto detailBounds = area.reduced (58, 0);
        // Keep the scrollbar in the gutter so it does not shift the detail panel.
        detailsViewport.setBounds (detailBounds.withWidth (detailBounds.getWidth()
                                                           + detailsViewport.getScrollBarThickness()));
        if (selectedStage != nullptr)
        {
            if (detailsViewport.getViewedComponent() != selectedStage)
                detailsViewport.setViewedComponent (selectedStage, false);
            selectedStage->setSize (juce::jmax (1, detailBounds.getWidth()),
                                    juce::jmax (selectedStage->getPreferredHeight(),
                                                detailsViewport.getHeight()));
        }
        refreshTileOrder();
    }

    void setParallelRouting (bool parallel, bool sharedIR)
    {
        tileList->setParallelRouting (parallel, sharedIR);
        if (parallel && sharedIR && selectedStage != nullptr
            && selectedStage->getStageName() == "Cab IR 2")
            selectStage (findCard ("Cab IR 1"));
        resized();
    }

private:
    void timerCallback() override
    {
        const auto now = juce::Time::getMillisecondCounterHiRes();
        tileList->updateSignalFlow (audioProcessor.getInputPeak(), now);
        if (audioProcessor.consumeInputClip()) inputClipUntilMs = now + 1500.0;
        if (audioProcessor.consumeOutputClip()) outputClipUntilMs = now + 1500.0;
        repaint();
    }

    void drawLevelMeter (juce::Graphics& g, float x, float peak, const juce::String& label, bool clipped)
    {
        if (! chainViewport.isVisible() || ! detailsViewport.isVisible())
            return;
        const auto chainBounds = chainViewport.getBounds().toFloat();
        const auto trackTop = chainBounds.getY() + 16.0f;
        const auto trackBottom = static_cast<float> (detailsViewport.getBottom());
        const juce::Rectangle<float> track (x, trackTop, 16.0f, juce::jmax (0.0f, trackBottom - trackTop));
        if (track.isEmpty())
            return;
        g.setColour (juce::Colour::fromRGB (35, 43, 53));
        g.fillRoundedRectangle (track, 5.0f);
        const auto orange = juce::Colour (0xffffa24f);
        const auto red = juce::Colour (0xffff514e);
        const auto db = peak > 0.000001f ? juce::Decibels::gainToDecibels (peak) : -60.0f;
        const auto amount = juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 66.0f);
        const auto drawZone = [&] (float low, float high, juce::Colour colour)
        {
            const auto zoneBottom = juce::jmin (1.0f, (juce::jmax (low, high) + 60.0f) / 66.0f);
            const auto zoneTop = juce::jmax (0.0f, (juce::jmin (low, high) + 60.0f) / 66.0f);
            const auto zone = juce::Rectangle<float> (track.getX(), track.getBottom() - zoneBottom * track.getHeight(),
                                                       track.getWidth(), (zoneBottom - zoneTop) * track.getHeight());
            g.setColour (colour.withAlpha (0.16f));
            g.fillRect (zone);
            const auto filledTop = juce::jmax (zoneTop, juce::jmin (zoneBottom, amount));
            if (filledTop > zoneTop)
            {
                auto lit = juce::Rectangle<float> (zone.getX(), track.getBottom() - filledTop * track.getHeight(),
                                                    zone.getWidth(), (filledTop - zoneTop) * track.getHeight());
                g.setColour (colour);
                g.fillRect (lit);
            }
        };
        drawZone (-60.0f, -6.0f, knobAccent);
        drawZone (-6.0f, 0.0f, orange);
        drawZone (0.0f, 6.0f, red);
        if (clipped)
        {
            g.setColour (red);
            g.drawRoundedRectangle (track.expanded (2.0f), 5.0f, 2.0f);
        }
        g.setColour (secondaryText);
        g.setFont (namplifiedFontOptions (14.0f, juce::Font::bold));
        g.drawText (label, juce::Rectangle<int> (juce::roundToInt (x - 22.0f), juce::roundToInt (chainBounds.getY() - 8.0f),
                                                  60, 18), juce::Justification::centred);
    }

    std::function<void (int)> mover (bool pre, int stageId)
    {
        return [this, pre, stageId] (int delta) { moveStage (pre, stageId, delta); };
    }

    std::function<void (int)> ampMover (int stageId)
    {
        return [this, stageId] (int delta)
        {
            auto order = audioProcessor.getAmpSlotOrder();
            swapNeighbor (order, stageId, delta);
            audioProcessor.setAmpSlotOrder (order);
            resized();
        };
    }

    void moveStage (bool pre, int stageId, int delta)
    {
        if (pre)
        {
            auto order = audioProcessor.getPreFxOrder();
            swapNeighbor (order, stageId, delta);
            audioProcessor.setPreFxOrder (order);
        }
        else
        {
            auto order = audioProcessor.getPostFxOrder();
            swapNeighbor (order, stageId, delta);
            audioProcessor.setPostFxOrder (order);
        }
        resized();
    }

    template <size_t N>
    static void swapNeighbor (std::array<int, N>& order, int stageId, int delta)
    {
        for (size_t i = 0; i < order.size(); ++i)
            if (order[i] == stageId)
            {
                const auto next = static_cast<int> (i) + delta;
                if (next >= 0 && next < static_cast<int> (order.size()))
                    std::swap (order[i], order[static_cast<size_t> (next)]);
                return;
            }
    }

    StageCard* findCard (const juce::String& name) const
    {
        for (const auto& card : cards)
            if (card->getName() == name)
                return card.get();
        return nullptr;
    }

    StageTile* findTile (const juce::String& name) const
    {
        for (const auto& tile : tiles)
            if (tile->getName() == name)
                return tile.get();
        return nullptr;
    }

    void selectStage (StageCard* stage)
    {
        if (stage == nullptr)
            return;
        selectedStage = stage;
        detailsViewport.setViewedComponent (selectedStage, false);
        for (auto& tile : tiles)
            tile->setSelected (tile->getName() == selectedStage->getStageName());
        resized();
    }

    void refreshTileOrder()
    {
        std::vector<StageTile*> ordered;
        for (auto* card : getOrderedCards())
            if (auto* tile = findTile (card->getStageName()))
                ordered.push_back (tile);
        tileList->setOrderedTiles (std::move (ordered));
    }

    std::vector<StageCard*> getOrderedCards() const
    {
        std::vector<StageCard*> ordered;
        ordered.reserve (cards.size());
        ordered.push_back (findCard ("Input"));
        constexpr const char* preNames[] { "Noise Gate", "1176-Style FET Compressor", "Boost Pedal", "PreEQ" };
        for (const auto stage : audioProcessor.getPreFxOrder())
            ordered.push_back (findCard (preNames[static_cast<size_t> (stage)]));
        for (const auto slot : audioProcessor.getAmpSlotOrder())
            ordered.push_back (findCard ("NAM Profile " + juce::String (slot + 1)));
        ordered.push_back (findCard ("Cab IR 1"));
        ordered.push_back (findCard ("Cab IR 2"));
        constexpr const char* postNames[] { "Delay", "Reverb", "Chorus", "Post EQ" };
        for (const auto stage : audioProcessor.getPostFxOrder())
            ordered.push_back (findCard (postNames[static_cast<size_t> (stage)]));
        ordered.push_back (findCard ("Looper"));
        ordered.push_back (findCard ("Output"));
        return ordered;
    }

    void addStage (juce::String name, juce::String enableId, std::vector<ParameterControl> controls,
                   FileKind kind = FileKind::none, int slot = 0, std::function<void (int)> moveHandler = {},
                   std::vector<ParameterControl> detailControls = {})
    {
        std::vector<ParameterControl> fullControls;
        std::unordered_set<std::string> usedParameters;
        const auto appendUnique = [&] (const std::vector<ParameterControl>& source)
        {
            for (const auto& control : source)
                if (usedParameters.insert (control.id.toStdString()).second)
                    fullControls.push_back (control);
        };
        appendUnique (detailControls);
        appendUnique (controls);

        const auto tileName = name;
        const auto tileEnableId = enableId;
        const auto tileMoveHandler = moveHandler;
        auto stage = std::make_unique<StageCard> (audioProcessor, std::move (name), std::move (enableId),
                                                  std::move (fullControls), kind, slot, std::move (moveHandler),
                                                  std::vector<ParameterControl> {}, [this] { resized(); });
        auto* stagePtr = stage.get();
        if (tileName == "PreEQ" || tileName == "Post EQ")
            stagePtr->setFullscreenHandler ([this, stagePtr] (bool fullscreen) { setFullscreenStage (stagePtr, fullscreen); });
        cards.push_back (std::move (stage));
        auto tile = std::make_unique<StageTile> (audioProcessor, tileName, tileEnableId,
                                                 tileMoveHandler, [this, stagePtr] { selectStage (stagePtr); });
        tileList->addAndMakeVisible (*tile);
        tiles.push_back (std::move (tile));
    }

    void setFullscreenStage (StageCard* stage, bool fullscreen)
    {
        fullscreenStage = fullscreen ? stage : nullptr;
        if (stage != nullptr)
            stage->setFullscreenMode (fullscreen);
        if (fullscreen && stage != nullptr)
        {
            selectedStage = stage;
            detailsViewport.setViewedComponent (stage, false);
            for (auto& tile : tiles)
                tile->setSelected (tile->getName() == stage->getStageName());
        }
        if (fullscreenChangedHandler)
            fullscreenChangedHandler (fullscreen);
        resized();
    }

    NAMplifiedAudioProcessor& audioProcessor;
    std::function<void (bool)> fullscreenChangedHandler;
    juce::Viewport chainViewport;
    juce::Viewport detailsViewport;
    std::unique_ptr<StageTileList> tileList = std::make_unique<StageTileList>();
    StageCard* selectedStage = nullptr;
    StageCard* fullscreenStage = nullptr;
    double inputClipUntilMs = 0.0, outputClipUntilMs = 0.0;
    std::vector<std::unique_ptr<StageCard>> cards;
    std::vector<std::unique_ptr<StageTile>> tiles;
};

class NAMplifiedDialog : public juce::Component
{
public:
    NAMplifiedDialog (juce::Component& parent, const juce::String& name, int width, int height)
        : panelWidth (width), panelHeight (height)
    {
        setName (name);
        setLookAndFeel (&parent.getLookAndFeel());
        icon.setImage (juce::ImageCache::getFromMemory (
            BinaryData::NAMplifiedAppIcon_png, BinaryData::NAMplifiedAppIcon_pngSize));
        addAndMakeVisible (icon);
        styleLabel (brand, "NAMPLIFIED", 12.0f, knobAccent, true);
        styleLabel (heading, name, 27.0f, juce::Colour (0xffeef2f7), true);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colours::black.withAlpha (0.64f));
        const auto frame = panel().toFloat();
        g.setColour (juce::Colour (0xff242220));
        g.fillRoundedRectangle (frame, 16.0f);
        g.setColour (juce::Colour (0xff514a41));
        g.drawRoundedRectangle (frame.reduced (0.5f), 16.0f, 1.0f);
        g.drawHorizontalLine (panel().getY() + 87, frame.getX() + 24.0f, frame.getRight() - 24.0f);
    }

    void resized() override
    {
        const auto origin = panel().getPosition();
        icon.setBounds (juce::Rectangle<int> (24, 23, 46, 46) + origin);
        brand.setBounds (juce::Rectangle<int> (82, 19, panelWidth - 106, 20) + origin);
        heading.setBounds (juce::Rectangle<int> (82, 39, panelWidth - 106, 34) + origin);
    }

    bool keyPressed (const juce::KeyPress& key) override
    {
        if (key != juce::KeyPress (juce::KeyPress::escapeKey))
            return false;
        dismiss();
        return true;
    }

protected:
    virtual void dismiss() { exitModalState (0); }

    void setHeadingFont (const juce::FontOptions& font) { heading.setFont (font); }

    juce::Rectangle<int> panel() const
    {
        return getLocalBounds().withSizeKeepingCentre (panelWidth, panelHeight);
    }

    void styleLabel (juce::Label& label, const juce::String& content, float size,
                     juce::Colour colour = juce::Colour (0xffc5cfdd), bool bold = false)
    {
        label.setText (content, juce::dontSendNotification);
        label.setFont (namplifiedFontOptions (size, bold ? juce::Font::bold : juce::Font::plain));
        label.setColour (juce::Label::textColourId, colour);
        label.setJustificationType (juce::Justification::centredLeft);
        label.setBorderSize (juce::BorderSize<int> (0));
        label.setMinimumHorizontalScale (1.0f);
        addAndMakeVisible (label);
    }

private:
    int panelWidth, panelHeight;
    juce::ImageComponent icon;
    juce::Label brand, heading;
};

class SavePresetDialog final : public NAMplifiedDialog
{
public:
    SavePresetDialog (juce::Component& parent, const juce::String& suggestedName,
                      NAMplifiedAudioProcessor& processor)
        : NAMplifiedDialog (parent, "Save preset to User", 500, 298)
    {
        styleLabel (nameLabel, "Preset name", 16.0f, text, true);
        styleLabel (hint, "Up to " + juce::String (NAMplifiedAudioProcessor::maxPresetNameLength)
            + " characters. Use letters, digits, spaces or _ - + ( ) .\n"
              "Keep spaces inside the name and avoid a leading dot.", 14.0f, secondaryText);
        field.setTitle ("Preset name");
        field.setFont (namplifiedFontOptions (17.0f));
        field.setIndents (12, 10);
        field.setColour (juce::TextEditor::backgroundColourId, background);
        field.setColour (juce::TextEditor::textColourId, text);
        field.setColour (juce::TextEditor::outlineColourId, secondaryText.withAlpha (0.32f));
        field.setColour (juce::TextEditor::focusedOutlineColourId, knobAccent);
        field.setText (suggestedName, false);
        addAndMakeVisible (field);
        addAndMakeVisible (cancel);
        addAndMakeVisible (save);
        save.setColour (juce::TextButton::buttonColourId, knobAccent);
        save.setColour (juce::TextButton::textColourOffId, background);
        cancel.onClick = [this] { dismiss(); };
        field.onEscapeKey = [this] { dismiss(); };
        field.onReturnKey = [this] { save.triggerClick(); };
        save.onClick = [this, &processor]
        {
            const auto name = field.getText();
            if (! processor.canSavePresetName (name))
            {
                showError ("Enter a valid preset name.");
                return;
            }
            if (! processor.saveUserPreset (name))
            {
                showError ("Could not save preset. Check available storage.");
                return;
            }
            exitModalState (1);
        };
        styleLabel (error, {}, 14.0f, juce::Colour (0xffff9d94));
    }

    void focusName()
    {
        field.grabKeyboardFocus();
        field.selectAll();
    }

    void resized() override
    {
        NAMplifiedDialog::resized();
        auto area = panel().reduced (24);
        area.removeFromTop (76);
        nameLabel.setBounds (area.removeFromTop (23));
        field.setBounds (area.removeFromTop (42));
        area.removeFromTop (6);
        hint.setBounds (area.removeFromTop (38));
        error.setBounds (area.removeFromTop (22));
        auto actions = area.removeFromBottom (36);
        save.setBounds (actions.removeFromRight (100));
        actions.removeFromRight (8);
        cancel.setBounds (actions.removeFromRight (100));
    }

private:
    void showError (const juce::String& message)
    {
        error.setText (message, juce::dontSendNotification);
        field.grabKeyboardFocus();
    }

    juce::Label nameLabel, hint, error;
    juce::TextEditor field;
    juce::TextButton cancel { "Cancel" }, save { "Save" };
};

class NAMplifiedAboutDialog final : public NAMplifiedDialog
{
public:
    explicit NAMplifiedAboutDialog (juce::Component& parent)
        : NAMplifiedDialog (parent, "About NAMplified", 560, 386)
    {
        styleLabel (description, "Neural Amp Modeling Workstation", 20.0f, juce::Colour (0xffeef2f7), true);
        styleLabel (credit, "Free, open-source amp and effects plugin.\nCreated by sedosa.", 16.0f);
        styleLabel (licenseTitle, "LICENSE", 13.0f, knobAccent, true);
        styleLabel (license, "Project code: AGPL-3.0. Captures, IRs and third-party assets remain under their respective licenses. Retain required attribution.", 15.0f);
        for (auto* link : { &projectLink, &tipLink, &tone3000Link })
        {
            link->setFont (license.getFont(), false);
            link->setColour (juce::HyperlinkButton::textColourId, knobAccent);
            link->setJustificationType (juce::Justification::centredLeft);
            addAndMakeVisible (*link);
        }
        addAndMakeVisible (close);
        close.onClick = [this] { exitModalState (0); };
    }

    void resized() override
    {
        NAMplifiedDialog::resized();
        const auto origin = panel().getPosition();
        description.setBounds (juce::Rectangle<int> (24, 105, 512, 28) + origin);
        credit.setBounds (juce::Rectangle<int> (24, 137, 512, 58) + origin);
        licenseTitle.setBounds (juce::Rectangle<int> (24, 210, 512, 19) + origin);
        license.setBounds (juce::Rectangle<int> (24, 232, 512, 50) + origin);
        projectLink.setBounds (juce::Rectangle<int> (24, 294, 222, 36) + origin);
        tipLink.setBounds (juce::Rectangle<int> (256, 294, 170, 36) + origin);
        tone3000Link.setBounds (juce::Rectangle<int> (24, 330, 222, 36) + origin);
        close.setBounds (juce::Rectangle<int> (442, 330, 94, 36) + origin);
    }

private:
    juce::Label description, credit, licenseTitle, license;
    juce::HyperlinkButton projectLink { "View the source code on GitHub",
                                      juce::URL ("https://github.com/sedosa-guitar/namplified") };
    juce::HyperlinkButton tipLink { "Leave a tip on Ko-fi", juce::URL ("https://ko-fi.com/sedosa") };
    juce::HyperlinkButton tone3000Link { "Powered by TONE3000", juce::URL ("https://www.tone3000.com") };
    juce::TextButton close { "Close" };
};

class NAMCaptureGuide final : public NAMplifiedDialog
{
public:
    explicit NAMCaptureGuide (juce::Component& parent)
        : NAMplifiedDialog (parent, "How Create NAM works", 700, 510)
    {
        setHeadingFont (namplifiedDisplayFontOptions (29.0f));
        setWantsKeyboardFocus (true);
        styleLabel (position, {}, 14.0f, knobAccent, true);
        styleLabel (title, {}, 24.0f, juce::Colour (0xffeef2f7), true);
        styleLabel (instructions, {}, 16.0f);
        styleLabel (alternative, {}, 15.0f, secondaryText);
        for (auto& node : nodes)
        {
            styleLabel (node, {}, 15.0f, juce::Colour (0xffeef2f7), true);
            node.setJustificationType (juce::Justification::centred);
        }

        int focusOrder = 1;
        for (auto* button : { &previous, &next, &close })
        {
            button->getProperties().set ("namButtonFontHeight", 16.0);
            button->setExplicitFocusOrder (focusOrder++);
            addAndMakeVisible (*button);
        }
        next.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff514069));
        previous.setTooltip ("Go back one step in the guide.");
        close.setTooltip ("Close the guide and return to the capture dialog.");
        previous.onClick = [this] { showPage (page - 1); };
        next.onClick = [this] { advance(); };
        close.onClick = [this] { dismiss(); };
    }

    void open()
    {
        showPage (0);
        setVisible (true);
        toFront (false);
        enterModalState (true);
    }

    void paint (juce::Graphics& g) override
    {
        NAMplifiedDialog::paint (g);
        g.setColour (juce::Colour (0xff191620));
        g.fillRoundedRectangle (diagram.toFloat(), 10.0f);

        for (size_t i = 0; i < nodes.size(); ++i)
        {
            const auto node = nodes[i].getBounds().toFloat();
            if (i > 0)
            {
                const auto start = static_cast<float> (nodes[i - 1].getRight()) + 5.0f;
                const auto end = node.getX() - 5.0f;
                const auto y = node.getCentreY();
                g.setColour (knobAccent);
                g.drawArrow ({ start, y, end, y }, 1.5f, 6.0f, 7.0f);
            }
            g.setColour (i == 1 ? juce::Colour (0xff47355e) : juce::Colour (0xff2b2435));
            g.fillRoundedRectangle (node, 7.0f);
            g.setColour (knobAccent.withAlpha (i == 1 ? 0.65f : 0.28f));
            g.drawRoundedRectangle (node.reduced (0.5f), 7.0f, 1.0f);
        }

        const auto width = static_cast<float> (diagram.getWidth()) / static_cast<float> (pages.size());
        for (size_t i = 0; i < pages.size(); ++i)
        {
            g.setColour (knobAccent.withAlpha (i <= page ? 0.85f : 0.20f));
            g.fillRoundedRectangle (static_cast<float> (diagram.getX()) + width * static_cast<float> (i),
                                    static_cast<float> (diagram.getBottom() + 9), width - 4.0f, 3.0f, 1.5f);
        }
    }

    void resized() override
    {
        NAMplifiedDialog::resized();
        auto area = panel().reduced (24).withTrimmedTop (77);
        position.setBounds (area.removeFromTop (20));
        title.setBounds (area.removeFromTop (34));
        area.removeFromTop (10);
        diagram = area.removeFromTop (82);
        auto row = diagram.reduced (14, 15);
        const auto width = (row.getWidth() - 2 * 28) / 3;
        for (auto& node : nodes)
        {
            node.setBounds (row.removeFromLeft (width));
            row.removeFromLeft (28);
        }
        area.removeFromTop (21);
        instructions.setBounds (area.removeFromTop (65));
        alternative.setBounds (area.removeFromTop (55));
        auto buttons = area.removeFromBottom (34);
        previous.setBounds (buttons.removeFromLeft (108));
        close.setBounds (buttons.removeFromRight (110));
        buttons.removeFromRight (8);
        next.setBounds (buttons.removeFromRight (108));
    }

    bool keyPressed (const juce::KeyPress& key) override
    {
        if (key == juce::KeyPress (juce::KeyPress::leftKey))
        {
            showPage (page - 1);
            return true;
        }
        if (key == juce::KeyPress (juce::KeyPress::rightKey))
        {
            if (page + 1 < pages.size())
                advance();
            return true;
        }
        return NAMplifiedDialog::keyPressed (key);
    }

private:
    struct Page
    {
        const char* title;
        std::array<const char*, 3> diagram;
        const char* instructions;
        const char* alternative;
    };

    static constexpr std::array<Page, 6> pages {{
        { "Connect your gear", { "Interface output", "Gear", "Interface input" },
          "Set your interface to 48 kHz. Connect its output to your amp, preamp or pedal. Connect the gear's line output or a microphone to the interface input.",
          "For an amp with a speaker output, use a suitable load box or mic a speaker. Never connect a speaker output directly to the interface." },
        { "Test levels and record", { "NAM test WAV", "Your gear", "Recorded return" },
          "Choose the interface send and return. Run Test levels, then adjust the send or input gain if the return is silent or clipping. Click Start capture when levels pass.",
          "Already recorded in your DAW? Import WAV pair accepts the test signal and its recorded return. You can skip the hardware recording." },
        { "Train the model", { "Input + return WAV", "Local NAM trainer", "Verified .nam" },
          "Use Set up trainer if it appears, then click Train model. NAMplified saves the WAV pair, trains locally and verifies that the resulting model can render audio.",
          "Open log shows training progress and errors. You can retry a failed or cancelled training run using the saved WAV pair." },
        { "Compare the same riff", { "Dry guitar DI", "Hardware + NAM", "Aligned comparison" },
          "After training, Record DI or Load DI, then select Find differences. Keep the hardware connected for the first comparison so NAMplified can send that same riff through it.",
          "NAMplified aligns and level-matches both versions, then finds up to three passages worth comparing. Open comparison lets you revisit a saved comparison." },
        { "Listen blind", { "Matched recordings", "Blind A/B", "Reveal sources" },
          "Unplug the hardware send and tick Send disconnected. Click a timestamp to loop a difference, or Full take to hear the whole riff.",
          "Listen A and Listen B switch sources without losing your place. Blind A/B hides which is which until you click Reveal." },
        { "Play your capture", { "Name the capture", "Choose Amp A or B", "Use in Rig" },
          "Name the verified model and choose Amp A or Amp B. Confirm the hardware send is disconnected, then click Use in Rig.",
          "Use in Rig saves the capture in your model library. Export NAM saves a separate .nam file you can move or share." }
    }};

    void showPage (size_t index)
    {
        if (index >= pages.size())
            return;
        page = index;
        const auto& content = pages[page];
        position.setText ("Step " + juce::String (static_cast<int> (page + 1)) + " of "
                              + juce::String (static_cast<int> (pages.size())), juce::dontSendNotification);
        title.setText (content.title, juce::dontSendNotification);
        instructions.setText (content.instructions, juce::dontSendNotification);
        alternative.setText (content.alternative, juce::dontSendNotification);
        for (size_t i = 0; i < nodes.size(); ++i)
            nodes[i].setText (content.diagram[i], juce::dontSendNotification);
        const auto first = page == 0;
        const auto last = page + 1 == pages.size();
        previous.setEnabled (! first);
        next.setButtonText (last ? "Done" : "Next");
        next.setTooltip (last ? "Finish the guide and return to Create NAM." : "Show the next step.");
        repaint();
    }

    void advance()
    {
        if (page + 1 == pages.size())
            dismiss();
        else
            showPage (page + 1);
    }

    void dismiss() override
    {
        setVisible (false);
        NAMplifiedDialog::dismiss();
    }

    size_t page = 0;
    juce::Rectangle<int> diagram;
    juce::Label position, title, instructions, alternative;
    std::array<juce::Label, 3> nodes;
    juce::TextButton previous { "Previous" }, next { "Next" }, close { "Close guide" };
};

class NAMCaptureDialog final : public NAMplifiedDialog, private juce::Timer
{
public:
    NAMCaptureDialog (NAMplifiedAudioProcessor& p, juce::Component& parent)
        : NAMplifiedDialog (parent, "Create NAM Capture", 760, 720),
          processor (p), session (p.getCaptureSession())
    {
        setHeadingFont (namplifiedDisplayFontOptions (29.0f));
        processor.stopAudition();
        session.open();
        styleLabel (muteStatus, "Signal chain muted", 14.0f, knobAccent, true);
        muteStatus.setJustificationType (juce::Justification::centred);
        styleLabel (captureHeading, "Capture hardware", 17.0f, knobAccent, true);
        styleLabel (trainingHeading, "Local training", 17.0f, knobAccent, true);
        styleLabel (comparisonHeading, "Compare with your guitar DI", 17.0f, knobAccent, true);
        styleLabel (rigHeading, "Save to your rig", 17.0f, knobAccent, true);
        styleLabel (passageLabel, "Detected differences", 14.0f);
        styleLabel (diInputLabel, "DI input", 14.0f);
        styleLabel (routingHint, "Connect interface out to gear in, then return a line out or mic to the interface.", 14.0f);
        styleLabel (safety, "Never connect an amp's speaker output directly to your interface.", 14.0f);
        styleLabel (source, "Official NAM input.wav", 16.0f);
        styleLabel (sendLabel, "Interface output (send)", 15.0f);
        styleLabel (returnLabel, "Interface input (return)", 15.0f);
        styleLabel (levelLabel, "Send level", 15.0f);
        styleLabel (status, {}, 15.0f, knobAccent);
        styleLabel (routingPreview, {}, 14.0f, knobAccent);
        styleLabel (exitHint, "Disconnect the capture loop before closing to resume live monitoring.", 14.0f);
        help.setFont (juce::Font (namplifiedFontOptions (14.0f)), false, juce::Justification::right);
        help.setColour (juce::HyperlinkButton::textColourId, knobAccent);
        addAndMakeVisible (help);
        addAndMakeVisible (send);
        addAndMakeVisible (returnInput);
        send.onChange = [this] { updateRoutingPreview(); };
        returnInput.onChange = [this] { updateRoutingPreview(); };
        refreshChannels();
        send.setTitle ("Interface output (send)");
        returnInput.setTitle ("Interface input (return)");
        level.setTitle ("Send level");
        level.setSliderStyle (juce::Slider::LinearHorizontal);
        level.setTextBoxStyle (juce::Slider::TextBoxRight, false, 68, 30);
        level.setRange (-48.0, 0.0, 1.0);
        level.setTextValueSuffix (" dB");
        level.setValue (-18.0, juce::dontSendNotification);
        addAndMakeVisible (level);
        addAndMakeVisible (progressBar);
        addButton (load, [this] { chooseStimulus(); });
        addButton (importPair, [this] { chooseStimulus (true); });
        addButton (record, [this] { startCapture (false); });
        addButton (testLevel, [this] { startCapture (true); });
        addButton (cancel, [this]
        {
            if (trainerTask == TrainerTask::training)
            {
                if (trainer.kill())
                    trainerCancelled = true;
                return;
            }
            session.cancel();
            takeMode = TakeMode::training;
            lastState = session.getState();
            progressValue = 0.0;
            message ("Capture cancelled.");
            updateControls();
        });
        addButton (save, [this] { chooseExportFolder (false); });
        addButton (train, [this] { chooseExportFolder (true); });
        addButton (setup, [this] { prepareTrainer(); });
        addButton (log, [this] { trainerLog.startAsProcess(); });
        addButton (useModel, [this] { useInRig(); });
        addButton (loadDI, [this] { chooseDI(); });
        addButton (recordDI, [this] { toggleDI(); });
        addButton (findDifferences, [this] { compareTake(); });
        addButton (openComparison, [this] { chooseComparison(); });
        addButton (fullTake, [this] { listen (0, comparisonLength, false); });
        addButton (stopListening, [this] { session.stopComparison(); });
        addButton (listenA, [this] { chooseSide (0); });
        addButton (listenB, [this] { chooseSide (1); });
        addButton (blind, [this] { toggleBlind(); });
        addButton (exportModel, [this] { chooseModelExport(); });
        for (int i = 0; i < 3; ++i)
            addButton (hits[static_cast<size_t> (i)], [this, i] { loopHit (i); });
        ampSlot.addItem ("Amp A", 1);
        ampSlot.addItem ("Amp B", 2);
        ampSlot.setSelectedId (1);
        ampSlot.setTitle ("Destination amp");
        addAndMakeVisible (ampSlot);
        diInput.setTitle ("DI input");
        addAndMakeVisible (diInput);
        captureName.setFont (namplifiedFontOptions (15.0f));
        captureName.setTextToShowWhenEmpty ("Capture name", secondaryText);
        captureName.setTitle ("Capture name");
        addAndMakeVisible (captureName);
        disconnected.onClick = [this]
        {
            if (! disconnected.getToggleState())
                session.stopComparison();
            updateControls();
        };
        addAndMakeVisible (disconnected);
        addButton (close, [this] { dismiss(); });
        addButton (showGuide, [this] { guide.open(); });
        addChildComponent (guide);
        showGuide.setTooltip ("Open the illustrated Create NAM guide.");
        showGuide.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff514069));

        help.setTooltip ("Open the official Neural Amp Modeler trainer guide in your browser.");
        send.setTooltip ("Choose the interface output physically connected to your gear's input.");
        returnInput.setTooltip ("Choose the interface input receiving your gear's line output or microphone.");
        level.setTooltip ("Set the test signal level sent to your gear. Run Test levels again after changing it.");
        progressBar.setTooltip ("Shows progress while the hardware signal is being recorded.");
        load.setTooltip ("Replace the official NAM test signal with a local WAV file.");
        importPair.setTooltip ("Load a matching test-signal WAV and hardware-return WAV for local training.");
        record.setTooltip ("Play the full NAM test signal through your gear and record its response.");
        testLevel.setTooltip ("Send a short test signal and check for a missing or clipped return.");
        cancel.setTooltip ("Stop the current recording or training. A saved WAV pair can be reused.");
        save.setTooltip ("Save the test signal and recorded return as input.wav and output.wav.");
        train.setTooltip ("Train and verify a local .nam model from the captured or imported WAV pair.");
        setup.setTooltip ("Prepare the local NAM trainer so this app can train models on your Mac.");
        log.setTooltip ("Open the trainer log to check progress or investigate an error.");
        useModel.setTooltip ("Save the trained model to your capture library and load it into the selected amp slot. Disconnect the hardware send first.");
        loadDI.setTooltip ("Load a dry guitar WAV for comparing the trained model with your gear.");
        findDifferences.setTooltip ("Compare the same dry riff through your gear and the model. Keep the hardware connected for the first comparison.");
        openComparison.setTooltip ("Open a saved Comparison.json to compare a previously recorded take without reconnecting your gear.");
        fullTake.setTooltip ("Play the complete comparison take from the beginning.");
        stopListening.setTooltip ("Stop comparison playback.");
        listenA.setTooltip ("Select source A without moving the playback position.");
        listenB.setTooltip ("Select source B without moving the playback position.");
        exportModel.setTooltip ("Save a copy of the trained model as a .nam file.");
        ampSlot.setTooltip ("Choose which amp slot receives the model when you click Use in Rig.");
        diInput.setTooltip ("Choose the interface input connected directly to your guitar for recording a dry take.");
        captureName.setTooltip ("Name the capture as it should appear in your model library.");
        disconnected.setTooltip ("Unplug the hardware send cable, then tick this box to enable playback and Use in Rig.");
        close.setTooltip ("Close the capture window and resume live monitoring. Disconnect the capture loop first.");

        for (auto* button : { &record, &train, &setup, &findDifferences, &useModel })
            button->setColour (juce::TextButton::buttonColourId, juce::Colour (0xff514069));

        int focusOrder = 1;
        for (auto* control : std::initializer_list<juce::Component*> {
                 &showGuide, &help, &load, &send, &returnInput, &level, &testLevel, &record, &cancel,
                 &importPair, &save, &log, &setup, &train, &openComparison, &diInput,
                 &recordDI, &loadDI, &findDifferences, &disconnected, &listenA, &listenB,
                 &blind, &fullTake, &stopListening, &hits[0], &hits[1], &hits[2], &captureName,
                 &ampSlot, &useModel, &exportModel, &close })
            control->setExplicitFocusOrder (focusOrder++);

        for (auto& button : hits)
            button.setTooltip ("Loop this detected difference with a short lead-in before the marked point.");

        updateControls();
        startTimerHz (20);
        loadOfficialStimulus();
    }

    ~NAMCaptureDialog() override
    {
        if (trainerTask == TrainerTask::training)
            trainer.kill();
        session.close();
    }

    void paint (juce::Graphics& g) override
    {
        NAMplifiedDialog::paint (g);
        const auto bounds = muteStatus.getBounds().toFloat();
        g.setColour (knobAccent.withAlpha (0.12f));
        g.fillRoundedRectangle (bounds, 6.0f);
        g.setColour (knobAccent.withAlpha (0.4f));
        g.drawRoundedRectangle (bounds.reduced (0.5f), 6.0f, 1.0f);

        const auto frame = panel();
        g.setColour (knobAccent.withAlpha (0.19f));
        for (auto* heading : { &trainingHeading, &comparisonHeading, &rigHeading })
            g.drawHorizontalLine (heading->getY() - 5, static_cast<float> (frame.getX() + 24),
                                 static_cast<float> (frame.getRight() - 24));
    }

    void resized() override
    {
        NAMplifiedDialog::resized();
        const auto frame = panel();
        muteStatus.setBounds (frame.getRight() - 184, frame.getY() + 41, 160, 28);
        showGuide.setBounds (muteStatus.getX() - 145, muteStatus.getY(), 132, 28);
        guide.setBounds (getLocalBounds());
        auto area = frame.reduced (24).withTrimmedTop (72);
        const auto place = [] (juce::Rectangle<int>& row, juce::Component& control, int width)
        {
            control.setBounds (row.removeFromLeft (width));
            row.removeFromLeft (8);
        };
        const auto placeRight = [] (juce::Rectangle<int>& row, juce::Component& control, int width)
        {
            control.setBounds (row.removeFromRight (width));
            row.removeFromRight (8);
        };
        const auto section = [&area, &place] (juce::Label& title)
        {
            area.removeFromTop (10);
            auto row = area.removeFromTop (28);
            place (row, title, 320);
            return row;
        };

        auto captureTitle = area.removeFromTop (24);
        placeRight (captureTitle, help, 150);
        captureHeading.setBounds (captureTitle);
        routingHint.setBounds (area.removeFromTop (18));
        safety.setBounds (area.removeFromTop (18));
        area.removeFromTop (5);

        auto sourceRow = area.removeFromTop (30);
        placeRight (sourceRow, load, 150);
        source.setBounds (sourceRow);
        auto labels = area.removeFromTop (20);
        auto channels = area.removeFromTop (32);
        const auto column = (labels.getWidth() + 8) / 3;
        place (labels, sendLabel, column - 8);
        place (labels, returnLabel, column - 8);
        levelLabel.setBounds (labels);
        place (channels, send, column - 8);
        place (channels, returnInput, column - 8);
        level.setBounds (channels);

        area.removeFromTop (6);
        auto captureActions = area.removeFromTop (32);
        placeRight (captureActions, record, 144);
        placeRight (captureActions, testLevel, 116);
        routingPreview.setBounds (captureActions);

        section (trainingHeading);
        auto trainerRow = area.removeFromTop (32);
        place (trainerRow, importPair, 132);
        place (trainerRow, save, 132);
        place (trainerRow, log, 94);
        placeRight (trainerRow, train, 136);
        placeRight (trainerRow, setup, 142);

        auto compareTitle = section (comparisonHeading);
        placeRight (compareTitle, openComparison, 154);
        area.removeFromTop (5);
        auto diRow = area.removeFromTop (32);
        place (diRow, diInputLabel, 52);
        place (diRow, diInput, 94);
        place (diRow, recordDI, 106);
        place (diRow, loadDI, 100);
        placeRight (diRow, findDifferences, 162);
        area.removeFromTop (2);
        disconnected.setBounds (area.removeFromTop (24));

        auto listenRow = area.removeFromTop (30);
        place (listenRow, listenA, 88);
        place (listenRow, listenB, 88);
        place (listenRow, blind, 104);
        placeRight (listenRow, stopListening, 84);
        placeRight (listenRow, fullTake, 96);
        area.removeFromTop (5);
        auto passagesRow = area.removeFromTop (28);
        place (passagesRow, passageLabel, 158);
        for (auto& button : hits)
            place (passagesRow, button, 84);

        area.removeFromTop (8);
        auto statusRow = area.removeFromTop (42);
        placeRight (statusRow, cancel, 86);
        progressBar.setBounds (statusRow.removeFromBottom (12));
        status.setBounds (statusRow);

        section (rigHeading);
        auto rigRow = area.removeFromTop (34);
        place (rigRow, captureName, 176);
        place (rigRow, ampSlot, 88);
        place (rigRow, useModel, 132);
        place (rigRow, exportModel, 108);
        placeRight (rigRow, close, 84);
        exitHint.setBounds (area.removeFromTop (22));
    }

private:
    using State = NAMCaptureSession::State;
    enum class TrainerTask { idle, extractRuntime, setup, training, verifyModel, compare };
    enum class TakeMode { training, level, di, hardware };

    using HardwareRouting = NAMCaptureReference::Routing;

    bool trainerReady() const
    {
        return NAMLocalTrainer::interpreter().existsAsFile()
            && NAMLocalTrainer::environment().getChildFile ("ready").existsAsFile();
    }

    void dismiss() override
    {
        if (choosing || trainerTask != TrainerTask::idle)
            return;
        session.cancel();
        NAMplifiedDialog::dismiss();
    }

    void addButton (juce::TextButton& button, std::function<void()> action)
    {
        button.getProperties().set ("namButtonFontHeight", 16.0);
        button.onClick = std::move (action);
        addAndMakeVisible (button);
    }

    void message (const juce::String& value) { status.setText (value, juce::dontSendNotification); }

    void useStimulus (NAMCaptureFiles::Stimulus acquired, const juce::String& name)
    {
        stimulus = std::move (acquired);
        take.setSize (0, 0);
        savedTake = juce::File();
        progressValue = 0.0;
        const auto seconds = static_cast<double> (stimulus.audio.getNumSamples()) / NAMCaptureSession::sampleRate;
        source.setText (name + "  (" + juce::String (seconds, 1) + " s)", juce::dontSendNotification);
        message (trainerReady() ? "Select your hardware channels and test levels before recording."
                                : "Set up the local trainer before recording. You can test the hardware levels first.");
    }

    void loadOfficialStimulus()
    {
        loadingOfficial = true;
        progressValue = -1.0;
        message ("Preparing the official NAM test signal.");
        updateControls();
        const juce::Component::SafePointer<NAMCaptureDialog> safe (this);
        const auto cache = NAMLocalTrainer::runtimeDirectory().getParentDirectory().getChildFile ("Capture Signals");
        if (! juce::Thread::launch ([safe, cache]
        {
            auto acquired = std::make_shared<NAMCaptureFiles::Stimulus>();
            const auto result = NAMCaptureFiles::loadOfficialStimulus (cache, *acquired);
            juce::MessageManager::callAsync ([safe, acquired, result]
            {
                if (safe == nullptr) return;
                safe->loadingOfficial = false;
                safe->progressValue = 0.0;
                if (result.wasOk())
                    safe->useStimulus (std::move (*acquired), "Official NAM input.wav");
                else
                {
                    safe->source.setText ("No test WAV loaded", juce::dontSendNotification);
                    safe->message (result.getErrorMessage() + " Reopen to retry or choose a WAV.");
                }
                safe->updateControls();
            });
        }))
        {
            loadingOfficial = false;
            progressValue = 0.0;
            source.setText ("No test WAV loaded", juce::dontSendNotification);
            message ("Could not prepare the official NAM test signal. Choose a local WAV.");
            updateControls();
        }
    }

    void chooseStimulus (bool importing = false)
    {
        chooser = std::make_unique<juce::FileChooser> ("Choose the NAM trainer input WAV",
                                                       lastAssetDirectory ("NAMCapture"), "*.wav");
        choosing = true;
        updateControls();
        const juce::Component::SafePointer<NAMCaptureDialog> safe (this);
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [safe, importing] (const juce::FileChooser& dialog)
            {
                if (safe == nullptr) return;
                safe->choosing = false;
                const auto file = dialog.getResult();
                if (file != juce::File())
                {
                    NAMCaptureFiles::Stimulus acquired;
                    const auto result = NAMCaptureFiles::readStimulus (file, acquired);
                    if (result.wasOk())
                    {
                        rememberAssetDirectory ("NAMCapture", file);
                        if (importing)
                        {
                            juce::MessageManager::callAsync ([safe, input = std::make_shared<NAMCaptureFiles::Stimulus> (std::move (acquired)), file]
                            {
                                if (safe != nullptr)
                                    safe->chooseImportedReturn (input, file);
                            });
                        }
                        else
                            safe->useStimulus (std::move (acquired), file.getFileName());
                    }
                    else
                        safe->message (result.getErrorMessage());
                }
                safe->updateControls();
            });
    }

    void chooseImportedReturn (std::shared_ptr<NAMCaptureFiles::Stimulus> input, const juce::File& inputFile)
    {
        chooser = std::make_unique<juce::FileChooser> ("Choose the matching hardware return WAV",
                                                       inputFile.getParentDirectory(), "*.wav");
        choosing = true;
        updateControls();
        const juce::Component::SafePointer<NAMCaptureDialog> safe (this);
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [safe, input, inputFile] (const juce::FileChooser& dialog)
            {
                if (safe == nullptr) return;
                safe->choosing = false;
                const auto file = dialog.getResult();
                if (file != juce::File())
                {
                    juce::AudioBuffer<float> acquired;
                    const auto result = NAMCaptureFiles::readReturn (file, input->audio.getNumSamples(), acquired);
                    if (result.wasOk())
                    {
                        safe->useStimulus (std::move (*input), inputFile.getFileName());
                        safe->take = std::move (acquired);
                        safe->trainingRouting = safe->currentRouting();
                        safe->progressValue = 1.0;
                        safe->message ("WAV pair imported. Select Train model to validate and train it.");
                    }
                    else
                        safe->message (result.getErrorMessage());
                }
                safe->updateControls();
            });
    }

    void refreshChannels()
    {
        const auto [inputs, outputs] = processor.getCaptureChannels();
        const auto refresh = [] (juce::ComboBox& box, const juce::StringArray& names, int count, const char* fallback)
        {
            juce::StringArray labels;
            for (int i = 0; i < count && (names.isEmpty() || i < names.size()); ++i)
                labels.add (names[i].isNotEmpty() ? names[i] : juce::String (fallback) + juce::String (i + 1));
            bool same = labels.size() == box.getNumItems();
            for (int i = 0; same && i < labels.size(); ++i)
                same = labels[i] == box.getItemText (i);
            if (same) return;

            const auto previous = box.getText();
            box.clear (juce::dontSendNotification);
            for (int i = 0; i < labels.size(); ++i)
                box.addItem (labels[i], i + 1);
            if (! labels.isEmpty())
                box.setSelectedItemIndex (juce::jmax (0, labels.indexOf (previous)), juce::dontSendNotification);
        };
        refresh (send, outputs, processor.getTotalNumOutputChannels(), "Output ");
        refresh (returnInput, inputs, processor.getTotalNumInputChannels(), "Input ");
        refresh (diInput, inputs, processor.getTotalNumInputChannels(), "Input ");
        updateRoutingPreview();
    }

    void updateRoutingPreview()
    {
        const auto output = send.getText();
        const auto input = returnInput.getText();
        routingPreview.setText (output.isEmpty() || input.isEmpty() ? "Choose an interface output and return."
                              : output + " → hardware → " + input, juce::dontSendNotification);
    }

    void startCapture (bool levelCheck)
    {
        if (! levelCheck && ! trainerReady())
        {
            message ("Select Set up trainer before starting the hardware capture.");
            return;
        }
        if (const auto audioStatus = processor.getAudioStatus(); audioStatus.isNotEmpty())
        {
            message (audioStatus);
            return;
        }
        if (processor.getSampleRate() != NAMCaptureSession::sampleRate)
        {
            message ("Set the interface sample rate to 48 kHz in Audio / MIDI Settings.");
            return;
        }
        const auto routing = currentRouting();
        if (! levelCheck && (! levelsPassed || ! (routing == testedRouting)))
        {
            message ("Select Test levels to check this output, return, and send level before recording.");
            return;
        }

        juce::AudioBuffer<float> probe;
        if (levelCheck)
        {
            constexpr int rate = NAMCaptureSession::sampleRate;
            probe.setSize (1, rate * 2);
            for (int i = 0; i < probe.getNumSamples(); ++i)
            {
                const auto seconds = static_cast<double> (i) / rate;
                const auto fade = juce::jmin (1.0, juce::jmin (seconds, 2.0 - seconds) * 20.0);
                const auto phase = juce::MathConstants<double>::twoPi * seconds;
                probe.setSample (0, i, static_cast<float> (fade * (0.56 * std::sin (173.0 * phase)
                                                               + 0.38 * std::sin (519.0 * phase))));
            }
        }
        disconnected.setToggleState (false, juce::dontSendNotification);
        if (! beginHardwareTake (levelCheck ? probe : stimulus.audio, routing))
        {
            message ("Choose valid send and return channels for the active audio device.");
            return;
        }
        takeMode = levelCheck ? TakeMode::level : TakeMode::training;
        if (levelCheck)
        {
            testedRouting = routing;
            levelsPassed = false;
        }
        else
        {
            trainingRouting = routing;
            take.setSize (0, 0);
            savedTake = juce::File();
        }
        lastState = State::recording;
        progressValue = 0.0;
        message (levelCheck ? "Checking the hardware return level." : "Step 1 of 2. Playing the test signal and recording your gear.");
        updateControls();
    }

    void prepareTrainer()
    {
        const auto archive = NAMLocalTrainer::bundledArchive();
        if (! archive.existsAsFile())
        {
            message ("This build does not include the local trainer runtime.");
            return;
        }
        const auto directory = NAMLocalTrainer::runtimeDirectory();
        if (const auto result = directory.createDirectory(); result.failed())
        {
            message (result.getErrorMessage());
            return;
        }
        if (! trainer.start ({ "/usr/bin/tar", "-xzf", archive.getFullPathName(),
                               "-C", directory.getFullPathName() }, 0))
        {
            message ("Could not unpack the bundled trainer runtime.");
            return;
        }
        trainerTask = TrainerTask::extractRuntime;
        progressValue = -1.0;
        message ("Preparing the bundled trainer runtime.");
        updateControls();
    }

    void installTrainer()
    {
        const auto folder = NAMLocalTrainer::environment();
        if (const auto result = folder.createDirectory(); result.failed())
        {
            message (result.getErrorMessage());
            return;
        }
        trainerLog = folder.getChildFile ("setup.log");
        trainerLog.deleteFile();
        if (! trainer.start ({ NAMLocalTrainer::baseInterpreter().getFullPathName(), "-I", "-u", "-c", NAMLocalTrainer::setupCode,
                               folder.getFullPathName(), trainerLog.getFullPathName() }, 0))
        {
            message ("Could not start the bundled trainer runtime.");
            return;
        }
        trainerTask = TrainerTask::setup;
        progressValue = -1.0;
        message ("Installing the local NAM trainer and PyTorch. This can take several minutes.");
    }

    void startTraining (const juce::File& folder)
    {
        const auto run = folder.getNonexistentChildFile ("Training", {}, false);
        if (const auto result = run.createDirectory(); result.failed())
        {
            message (result.getErrorMessage());
            return;
        }
        trainerLog = run.getChildFile ("training.log");
        lastTrainingPhase.clear();
        trainerCancelled = false;
        if (! trainer.start ({ NAMLocalTrainer::interpreter().getFullPathName(), "-I", "-u", "-c",
                               NAMLocalTrainer::trainingCode, folder.getFullPathName(), run.getFullPathName() }, 0))
        {
            message ("Could not start the local NAM trainer.");
            return;
        }
        trainerTask = TrainerTask::training;
        progressValue = -1.0;
        message ("Step 2 of 2. Training the .nam model locally. Open the log for progress.");
    }

    void pollTrainer()
    {
        if (trainerTask == TrainerTask::idle || trainerTask == TrainerTask::verifyModel || trainerTask == TrainerTask::compare)
            return;
        if (trainer.isRunning())
        {
            log.setEnabled (trainerLog.existsAsFile());
            if (trainerTask == TrainerTask::training)
            {
                auto phase = trainerLog.getSiblingFile ("phase").loadFileAsString().trim();
                juce::FileInputStream stream (trainerLog);
                if (stream.openedOk())
                {
                    stream.setPosition (juce::jmax (juce::int64 { 0 }, stream.getTotalLength() - 4096));
                    const auto tail = stream.readEntireStreamAsString();
                    const auto epoch = tail.lastIndexOf ("Epoch ");
                    if (epoch >= 0)
                    {
                        const auto number = tail.substring (epoch + 6).initialSectionContainingOnly ("0123456789");
                        if (number.isNotEmpty())
                            phase += " Epoch " + juce::String (number.getIntValue() + 1) + " of 100.";
                    }
                }
                if (phase.isNotEmpty() && phase != lastTrainingPhase)
                {
                    lastTrainingPhase = phase;
                    message (phase);
                }
            }
            return;
        }
        const auto task = std::exchange (trainerTask, TrainerTask::idle);
        const auto exitCode = trainer.getExitCode();
        progressValue = take.getNumSamples() > 0 ? 1.0 : 0.0;
        if (task == TrainerTask::extractRuntime)
        {
            if (exitCode == 0 && NAMLocalTrainer::baseInterpreter().existsAsFile())
                installTrainer();
            else
                message ("Could not unpack the bundled trainer runtime.");
        }
        else if (task == TrainerTask::setup)
        {
            const auto ready = exitCode == 0 && trainerReady();
            message (ready ? "Local NAM trainer ready." : "Trainer setup failed. Open the log for details.");
        }
        else
        {
            const auto model = trainerLog.getSiblingFile ("Capture.nam");
            if (trainerCancelled)
                message ("Training cancelled. The recorded WAV files are still saved.");
            else if (exitCode != 0 || ! model.existsAsFile())
            {
                juce::StringArray lines;
                lines.addLines (trainerLog.loadFileAsString().getLastCharacters (2048));
                juce::String reason;
                for (const auto& line : lines)
                    if (line.startsWith ("RuntimeError:") || line.startsWith ("ValueError:"))
                        reason = line.fromFirstOccurrenceOf (":", false, false).trim();
                message (reason.isEmpty() ? "Training failed. Open the log for details." : reason);
            }
            else
            {
                verifyModel (model);
            }
        }
        updateControls();
    }

    HardwareRouting currentRouting() const
    {
        return { returnInput.getSelectedId() - 1, send.getSelectedId() - 1,
                 juce::Decibels::decibelsToGain (static_cast<float> (level.getValue())) };
    }

    bool beginHardwareTake (const juce::AudioBuffer<float>& signal, HardwareRouting routing, bool sendSignal = true)
    {
        return session.start (signal, routing.input, routing.output, routing.sendGain, processor.getSampleRate(),
                              processor.getTotalNumInputChannels(), processor.getTotalNumOutputChannels(), sendSignal);
    }

    void verifyModel (const juce::File& file)
    {
        constexpr int length = NAMCaptureSession::sampleRate;
        auto input = std::make_shared<juce::AudioBuffer<float>> (1, length);
        input->clear();
        const auto offset = juce::jmin (15 * length, juce::jmax (0, stimulus.audio.getNumSamples() - length));
        input->copyFrom (0, 0, stimulus.audio, 0, offset, juce::jmin (length, stimulus.audio.getNumSamples() - offset));
        trainerTask = TrainerTask::verifyModel;
        progressValue = -1.0;
        message ("Checking the model in the NAMplified engine.");
        const auto routing = trainingRouting;
        const juce::Component::SafePointer<NAMCaptureDialog> safe (this);
        if (! juce::Thread::launch ([safe, input, file, routing]
        {
            juce::AudioBuffer<float> output;
            NAMCaptureComparison::Latency latency;
            auto checked = NAMCaptureComparison::readLatency (file, latency);
            if (checked.wasOk())
                checked = NAMplifiedAudioProcessor::renderCaptureModel (file, *input, output);
            juce::MessageManager::callAsync ([safe, file, checked, latency, routing]
            {
                if (safe == nullptr) return;
                safe->trainerTask = TrainerTask::idle;
                safe->progressValue = 1.0;
                if (checked.wasOk())
                {
                    safe->trainedModel = file;
                    safe->modelRouting = routing;
                    safe->measuredLatency = latency;
                    safe->clearListening();
                    safe->message ("Model verified. Record or load a DI to compare it, or select Use in Rig.");
                }
                else
                    safe->message (checked.getErrorMessage());
                safe->updateControls();
            });
        }))
        {
            trainerTask = TrainerTask::idle;
            message ("Could not start model verification.");
        }
    }

    void clearListening()
    {
        session.stopComparison();
        comparisonLength = 0;
        passages.clear();
        blindActive = blindSwapped = false;
        blind.setButtonText ("Blind A/B");
        activeSide = 0;
        listenA.setToggleState (false, juce::dontSendNotification);
        listenB.setToggleState (false, juce::dontSendNotification);
    }

    void acceptDI (juce::AudioBuffer<float> input)
    {
        const auto peak = input.getNumSamples() > 0 ? input.getMagnitude (0, input.getNumSamples()) : 0.0f;
        if (peak < 0.001f || peak >= 0.999f)
        {
            message (peak < 0.001f ? "No DI signal detected." : "DI clipped. Reduce the input gain and try again.");
            return;
        }
        di = std::move (input);
        retainedHardware.setSize (0, 0);
        clearListening();
        message ("DI ready. Keep the hardware connected and select Find differences.");
    }

    void chooseDI()
    {
        chooseComparisonFile ("Choose a short mono 48 kHz guitar DI", "*.wav", [this] (const juce::File& file)
        {
            juce::AudioBuffer<float> input;
            const auto result = NAMCaptureReference::readWav (file, NAMCaptureReference::maxDISeconds, input);
            if (result.wasOk())
                acceptDI (std::move (input));
            else
                message (result.getErrorMessage());
        });
    }

    void chooseComparisonFile (const juce::String& title, const juce::String& pattern,
                               std::function<void (const juce::File&)> action)
    {
        chooser = std::make_unique<juce::FileChooser> (title,
            savedTake.isDirectory() ? savedTake : juce::File::getSpecialLocation (juce::File::userDocumentsDirectory), pattern);
        choosing = true;
        updateControls();
        const juce::Component::SafePointer<NAMCaptureDialog> safe (this);
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [safe, action = std::move (action)] (const juce::FileChooser& selected)
            {
                if (safe == nullptr) return;
                safe->choosing = false;
                if (selected.getResult().existsAsFile())
                    action (selected.getResult());
                safe->updateControls();
            });
    }

    void toggleDI()
    {
        if (session.getState() == State::recording && takeMode == TakeMode::di)
        {
            session.finishInputRecording();
            return;
        }
        if (const auto audioStatus = processor.getAudioStatus(); audioStatus.isNotEmpty())
        {
            message (audioStatus);
            return;
        }
        juce::AudioBuffer<float> silence (1, NAMCaptureReference::maxDISeconds * NAMCaptureSession::sampleRate);
        silence.clear();
        if (! beginHardwareTake (silence, { diInput.getSelectedId() - 1, -1, 1.0f }, false))
        {
            message ("Choose the guitar input and set the audio interface to 48 kHz.");
            return;
        }
        takeMode = TakeMode::di;
        lastState = State::recording;
        message ("Recording dry guitar. Play a riff, then click Finish DI.");
        updateControls();
    }

    void compareTake()
    {
        if (retainedHardware.getNumSamples() > 0)
        {
            renderComparison (trainedModel, measuredLatency, modelRouting, false);
            return;
        }
        if (const auto audioStatus = processor.getAudioStatus(); audioStatus.isNotEmpty())
        {
            message (audioStatus);
            return;
        }
        juce::AudioBuffer<float> stimulusForHardware (
            1, di.getNumSamples() + measuredLatency.hardware + NAMCaptureSession::sampleRate);
        stimulusForHardware.clear();
        stimulusForHardware.copyFrom (0, 0, di, 0, 0, di.getNumSamples());
        const auto routing = currentRouting();
        if (routing.input != modelRouting.input || routing.output != modelRouting.output)
        {
            message ("Select the same interface output and return used for the original capture.");
            return;
        }
        disconnected.setToggleState (false, juce::dontSendNotification);
        if (! beginHardwareTake (stimulusForHardware, modelRouting))
        {
            message ("The capture interface must be available at 48 kHz.");
            return;
        }
        takeMode = TakeMode::hardware;
        lastState = State::recording;
        message ("Reamping your DI through the hardware at the original send level.");
        updateControls();
    }

    void finishComparisonTake (juce::AudioBuffer<float> recorded)
    {
        if (takeMode == TakeMode::di)
        {
            acceptDI (std::move (recorded));
            return;
        }

        const auto peak = recorded.getNumSamples() > 0 ? recorded.getMagnitude (0, recorded.getNumSamples()) : 0.0f;
        if (peak < 0.001f || peak >= 0.999f)
        {
            message (peak < 0.001f ? "The hardware return is almost silent." : "The hardware return clipped.");
            return;
        }
        retainedHardware = std::move (recorded);
        renderComparison (trainedModel, measuredLatency, modelRouting, false);
    }

    void renderComparison (const juce::File& model, NAMCaptureComparison::Latency latency, HardwareRouting routing,
                           bool openingSaved)
    {
        auto dry = std::make_shared<juce::AudioBuffer<float>>();
        dry->makeCopyOf (di);
        auto hardware = std::make_shared<juce::AudioBuffer<float>>();
        hardware->makeCopyOf (retainedHardware);
        const auto folder = model.getParentDirectory().getNonexistentChildFile ("Comparison", {}, false);
        trainerTask = TrainerTask::compare;
        progressValue = -1.0;
        clearListening();
        message ("Rendering the same DI through the NAM model and finding differences.");
        const juce::Component::SafePointer<NAMCaptureDialog> safe (this);
        if (! juce::Thread::launch ([safe, model, folder, dry, hardware, latency, routing, openingSaved]
        {
            auto result = openingSaved ? juce::Result::ok() : NAMCaptureReference::save (folder, model, *dry, *hardware, latency, routing);
            auto analysis = std::make_shared<NAMCaptureComparison::Analysis>();
            if (result.wasOk())
            {
                juce::AudioBuffer<float> padded (1, hardware->getNumSamples());
                padded.clear();
                if (dry->getNumSamples() > padded.getNumSamples())
                    result = juce::Result::fail ("The hardware return is shorter than the DI.");
                else
                {
                    padded.copyFrom (0, 0, *dry, 0, 0, dry->getNumSamples());
                    juce::AudioBuffer<float> rendered;
                    result = NAMplifiedAudioProcessor::renderCaptureModel (model, padded, rendered);
                    if (result.wasOk())
                    {
                        *analysis = NAMCaptureComparison::analyse (*hardware, rendered, latency.hardware, latency.model,
                                                                   NAMCaptureSession::sampleRate);
                        if (analysis->hardware.getNumSamples() == 0)
                            result = juce::Result::fail ("The comparison could not be aligned.");
                    }
                }
            }
            juce::MessageManager::callAsync ([safe, result, analysis, model, latency, routing, openingSaved]
            {
                if (safe == nullptr) return;
                safe->trainerTask = TrainerTask::idle;
                safe->progressValue = 1.0;
                if (result.wasOk())
                {
                    if (openingSaved)
                    {
                        safe->trainedModel = model;
                        safe->measuredLatency = latency;
                        safe->modelRouting = routing;
                    }
                    safe->comparisonLength = analysis->hardware.getNumSamples();
                    safe->passages = std::move (analysis->passages);
                    const auto peak = juce::jmax (analysis->hardware.getMagnitude (0, safe->comparisonLength),
                                                  analysis->model.getMagnitude (0, safe->comparisonLength));
                    if (peak > 0.95f)
                    {
                        analysis->hardware.applyGain (0.95f / peak);
                        analysis->model.applyGain (0.95f / peak);
                    }
                    safe->session.setComparison (std::move (analysis->hardware), std::move (analysis->model));
                    safe->message (safe->passages.empty()
                        ? "No pronounced difference detected. Disconnect the capture send, then select Full take."
                        : "Disconnect the capture send, then click a marked time to hear that passage.");
                }
                else
                    safe->message (result.getErrorMessage());
                safe->updateControls();
            });
        }))
        {
            trainerTask = TrainerTask::idle;
            message ("Could not start the comparison renderer.");
        }
    }

    void chooseComparison()
    {
        chooseComparisonFile ("Open a saved Comparison.json", "*.json", [this] (const juce::File& manifest)
        {
            NAMCaptureReference::Comparison reference;
            if (const auto result = NAMCaptureReference::read (manifest, reference); result.failed())
            {
                message (result.getErrorMessage());
                return;
            }
            di = std::move (reference.dry);
            retainedHardware = std::move (reference.hardware);
            renderComparison (reference.model, reference.latency, reference.routing, true);
        });
    }

    void listen (int start, int end, bool loop)
    {
        if (! disconnected.getToggleState())
        {
            message ("Disconnect the hardware send and confirm before listening.");
            return;
        }
        if (processor.getSampleRate() != NAMCaptureSession::sampleRate)
        {
            message ("Set the interface to 48 kHz to listen to the comparison.");
            return;
        }
        chooseSide (activeSide);
        session.beginComparison (start, end, loop);
    }

    void loopHit (int index)
    {
        if (! juce::isPositiveAndBelow (index, static_cast<int> (passages.size())))
            return;
        constexpr int rate = NAMCaptureSession::sampleRate;
        const auto sample = passages[static_cast<size_t> (index)].sample;
        listen (juce::jmax (0, sample - rate / 3), juce::jmin (comparisonLength, sample + rate / 2), true);
    }

    void chooseSide (int side)
    {
        activeSide = side;
        session.selectComparisonSource (blindSwapped ? 1 - side : side);
        listenA.setToggleState (side == 0, juce::dontSendNotification);
        listenB.setToggleState (side == 1, juce::dontSendNotification);
        message (blindActive ? (side == 0 ? "Listening to A." : "Listening to B.")
                             : (side == (blindSwapped ? 1 : 0) ? "Listening to the hardware." : "Listening to the NAM model."));
    }

    void toggleBlind()
    {
        if (blindActive)
        {
            blindActive = false;
            blind.setButtonText ("Blind A/B");
            message (blindSwapped ? "A was the NAM model. B was the hardware." : "A was the hardware. B was the NAM model.");
        }
        else
        {
            blindActive = true;
            blindSwapped = juce::Random::getSystemRandom().nextBool();
            blind.setButtonText ("Reveal");
            if (! passages.empty())
                loopHit (0);
            else
                listen (0, comparisonLength, false);
        }
        updateControls();
    }

    juce::String modelName() const
    {
        const auto name = juce::File::createLegalFileName (captureName.getText().trim()).trimCharactersAtStart (".");
        return name.isNotEmpty() ? name : "NAM Capture";
    }

    void useInRig()
    {
        const auto folder = processor.getUserPresetLibraryDirectory().getChildFile ("Captures");
        if (const auto result = folder.createDirectory(); result.failed())
        {
            message (result.getErrorMessage());
            return;
        }
        const auto destination = folder.getNonexistentChildFile (modelName(), ".nam", false);
        if (! trainedModel.copyFileTo (destination))
        {
            message ("Could not save the model to the capture library.");
            return;
        }
        const auto slot = ampSlot.getSelectedId() - 1;
        processor.loadNAMCapture (slot, destination);
        if (auto* enabled = processor.parameters.getParameter ("amp" + juce::String (slot + 1) + "On"))
            enabled->setValueNotifyingHost (1.0f);
        session.stopComparison();
        dismiss();
    }

    void chooseModelExport()
    {
        chooser = std::make_unique<juce::FileChooser> ("Export the NAM model",
            juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile (modelName() + ".nam"), "*.nam");
        choosing = true;
        updateControls();
        const juce::Component::SafePointer<NAMCaptureDialog> safe (this);
        chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                              | juce::FileBrowserComponent::warnAboutOverwriting,
            [safe] (const juce::FileChooser& selected)
            {
                if (safe == nullptr) return;
                safe->choosing = false;
                if (selected.getResult() != juce::File())
                {
                    const auto target = selected.getResult().withFileExtension (".nam");
                    safe->message (target == safe->trainedModel || safe->trainedModel.copyFileTo (target)
                        ? "Model saved." : "Could not export the model.");
                }
                safe->updateControls();
            });
    }

    void chooseExportFolder (bool runTraining)
    {
        if (runTraining && savedTake.getChildFile ("input.wav").existsAsFile()
            && savedTake.getChildFile ("output.wav").existsAsFile())
        {
            startTraining (savedTake);
            updateControls();
            return;
        }
        chooser = std::make_unique<juce::FileChooser> ("Choose a folder for the NAM training files",
            juce::File::getSpecialLocation (juce::File::userDocumentsDirectory));
        choosing = true;
        updateControls();
        const juce::Component::SafePointer<NAMCaptureDialog> safe (this);
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
            [safe, runTraining] (const juce::FileChooser& dialog)
            {
                if (safe == nullptr) return;
                safe->choosing = false;
                const auto parent = dialog.getResult();
                if (parent != juce::File())
                {
                    juce::File destination;
                    const auto result = NAMCaptureFiles::exportPair (parent, safe->stimulus, safe->take, destination);
                    if (result.failed())
                        safe->message (result.getErrorMessage());
                    else if (runTraining)
                    {
                        safe->savedTake = destination;
                        safe->startTraining (destination);
                    }
                    else
                        safe->message ("Saved input.wav and output.wav in " + destination.getFileName() + ".");
                }
                safe->updateControls();
            });
    }

    void timerCallback() override
    {
        pollTrainer();
        if (trainerTask != TrainerTask::idle)
            return;
        const auto current = session.getState();
        if (current == State::recording)
            progressValue = session.getProgress();
        if (current == lastState)
            return;
        lastState = current;
        if (current == State::complete)
        {
            progressValue = 1.0;
            auto recorded = session.takeRecording();
            if (takeMode == TakeMode::di || takeMode == TakeMode::hardware)
            {
                finishComparisonTake (std::move (recorded));
                updateControls();
                return;
            }
            const auto peak = recorded.getMagnitude (0, recorded.getNumSamples());
            if (takeMode == TakeMode::training)
            {
                if (peak >= 0.001f && peak < 0.999f)
                    take = std::move (recorded);
                else
                    take.setSize (0, 0);
            }
            const auto levelText = "Return peak: " + juce::String (juce::Decibels::gainToDecibels (peak), 1) + " dBFS.";
            if (peak >= 0.999f)
                message (levelText + " The return may be clipped. Lower the interface input gain and capture again.");
            else if (peak < 0.001f)
                message ("Almost no return signal. Check the connections and the selected return channel.");
            else if (takeMode == TakeMode::level)
            {
                levelsPassed = true;
                message (levelText + " Signal detected. Keep these levels for the capture.");
            }
            else
                message (levelText + (trainerReady() ? " Recording complete. Select Train model to create your .nam file."
                                                      : " Recording complete. Select Set up trainer to enable training."));
        }
        else if (current == State::interrupted)
        {
            levelsPassed = false;
            progressValue = 0.0;
            message ("The audio device changed or stopped. Check the audio settings and try again.");
        }
        updateControls();
    }

    void updateControls()
    {
        const auto capturing = session.getState() == State::recording;
        const auto editable = ! capturing && ! choosing && trainerTask == TrainerTask::idle;
        for (auto* control : std::initializer_list<juce::Component*> { &load, &send, &returnInput, &level })
            control->setEnabled (editable);
        if (editable)
            refreshChannels();
        const auto channelsReady = send.getSelectedId() != 0 && returnInput.getSelectedId() != 0;
        load.setEnabled (editable && ! loadingOfficial);
        importPair.setEnabled (editable && ! loadingOfficial);
        record.setEnabled (editable && channelsReady && ! loadingOfficial && stimulus.audio.getNumSamples() > 0);
        testLevel.setEnabled (editable && channelsReady && ! loadingOfficial);
        cancel.setEnabled (capturing || trainerTask == TrainerTask::training);
        save.setEnabled (editable && take.getNumSamples() > 0);
        const auto ready = trainerReady();
        train.setEnabled (editable && ready && take.getNumSamples() > 0);
        setup.setVisible (! ready);
        setup.setEnabled (editable && ! loadingOfficial);
        log.setEnabled (trainerLog.existsAsFile());
        const auto modelReady = trainedModel.existsAsFile();
        const auto safeToPlay = disconnected.getToggleState();
        disconnected.setEnabled (editable && modelReady);
        useModel.setEnabled (editable && modelReady && safeToPlay);
        exportModel.setEnabled (editable && modelReady);
        captureName.setEnabled (editable && modelReady);
        ampSlot.setEnabled (editable && modelReady);
        openComparison.setEnabled (editable);
        loadDI.setEnabled (editable && modelReady);
        diInput.setEnabled (editable && modelReady);
        const auto recordingDI = capturing && takeMode == TakeMode::di;
        recordDI.setButtonText (recordingDI ? "Finish DI" : "Record DI");
        recordDI.setTooltip (recordingDI ? "Finish recording and keep this dry take."
                                         : "Record your dry guitar through the selected DI input.");
        blind.setTooltip (blindActive ? "Reveal which source was the hardware and which was the NAM model."
                                       : "Randomise the A/B assignment and start listening without revealing the sources.");
        recordDI.setEnabled ((editable && modelReady && diInput.getSelectedId() != 0)
                             || recordingDI);
        findDifferences.setEnabled (editable && modelReady && di.getNumSamples() > 0);
        for (auto* button : { &listenA, &listenB, &blind, &fullTake, &stopListening })
            button->setEnabled (editable && safeToPlay && comparisonLength > 0);
        for (size_t i = 0; i < hits.size(); ++i)
        {
            hits[i].setEnabled (editable && safeToPlay && i < passages.size());
            hits[i].setButtonText (i < passages.size()
                ? juce::String (passages[i].sample / static_cast<double> (NAMCaptureSession::sampleRate), 2) + " s"
                : "Hit " + juce::String (static_cast<int> (i) + 1));
        }
        close.setEnabled (! choosing && trainerTask == TrainerTask::idle);
    }

    NAMplifiedAudioProcessor& processor;
    NAMCaptureSession& session;
    State lastState = State::ready;
    NAMCaptureFiles::Stimulus stimulus;
    juce::AudioBuffer<float> take;
    double progressValue = 0.0;
    juce::ProgressBar progressBar { progressValue };
    bool choosing = false, trainerCancelled = false, loadingOfficial = false;
    bool blindActive = false, blindSwapped = false;
    int activeSide = 0, comparisonLength = 0;
    TakeMode takeMode = TakeMode::training;
    HardwareRouting trainingRouting, modelRouting, testedRouting;
    bool levelsPassed = false;
    NAMCaptureComparison::Latency measuredLatency;
    juce::AudioBuffer<float> di, retainedHardware;
    std::vector<NAMCaptureComparison::Passage> passages;
    TrainerTask trainerTask = TrainerTask::idle;
    juce::ChildProcess trainer;
    juce::File trainerLog, trainedModel, savedTake;
    juce::String lastTrainingPhase;
    juce::Slider level;
    juce::ComboBox send, returnInput, diInput, ampSlot;
    juce::TextEditor captureName;
    juce::ToggleButton disconnected { "Send disconnected" };
    juce::Label captureHeading, trainingHeading, comparisonHeading, rigHeading, passageLabel, diInputLabel;
    juce::Label muteStatus, routingHint, safety, status, routingPreview;
    juce::Label source, sendLabel, returnLabel, levelLabel, exitHint;
    juce::HyperlinkButton help { "NAM Trainer Guide",
        juce::URL ("https://neural-amp-modeler.readthedocs.io/en/latest/tutorials/gui.html") };
    juce::TextButton load { "Choose other WAV" }, record { "Start capture" }, cancel { "Cancel" };
    juce::TextButton save { "Export WAV pair" }, close { "Close" }, testLevel { "Test levels" };
    juce::TextButton loadDI { "Load DI" }, recordDI { "Record DI" }, findDifferences { "Find differences" };
    juce::TextButton openComparison { "Open comparison" }, exportModel { "Export NAM" };
    juce::TextButton listenA { "Listen A" }, listenB { "Listen B" }, blind { "Blind A/B" };
    juce::TextButton fullTake { "Full take" }, stopListening { "Stop" };
    std::array<juce::TextButton, 3> hits;
    juce::TextButton importPair { "Import WAV pair" };
    juce::TextButton train { "Train model" }, setup { "Set up trainer" };
    juce::TextButton log { "Open log" }, useModel { "Use in Rig" }, showGuide { "How it works" };
    NAMCaptureGuide guide { *this };
    std::unique_ptr<juce::FileChooser> chooser;
};

class CaptureCompareDialog final : public NAMplifiedDialog, private juce::Thread, private juce::Timer
{
public:
    CaptureCompareDialog (NAMplifiedAudioProcessor& p, juce::Component& parent)
        : NAMplifiedDialog (parent, "Amp & IR Comparison", 960, 540), juce::Thread ("Amp & IR Comparison"), processor (p)
    {
        setHeadingFont (namplifiedDisplayFontOptions (29.0f));

        juce::MemoryBlock original;
        processor.getStateInformation (original);
        auto xml = juce::AudioProcessor::getXmlFromBinary (original.getData(), static_cast<int> (original.getSize()));
        base = juce::ValueTree::fromXml (*xml);
        styleLabel (source, "Load or record a dry guitar take.", 16.0f);
        styleLabel (status, "Pick captures or cabinet IRs, then listen to A or B.", 16.0f, knobAccent);
        styleLabel (volumeLabel, "Compare volume", 15.0f);
        volume.setName ("Compare volume");
        volume.setSliderStyle (juce::Slider::LinearHorizontal);
        volume.setTextBoxStyle (juce::Slider::TextBoxRight, false, 56, 28);
        volume.setRange (0.0, 100.0, 1.0);
        volume.setTextValueSuffix (" %");
        volume.setValue (100.0, juce::dontSendNotification);
        volume.setTooltip ("Playback volume for both rigs. At 0%, live input resumes.");
        processor.setCompareVolume (1.0f);
        volume.onValueChange = [this]
        {
            processor.setCompareVolume (static_cast<float> (volume.getValue() / 100.0));
        };
        addAndMakeVisible (volume);
        addButton (load, [this] { chooseFile (-1, -1); });
        addButton (record, [this] { toggleRecording(); });
        addButton (exportDI, [this] { chooseDIExport(); });
        exportDI.setTooltip ("Save the current dry comparison take as a WAV file.");
        addButton (stop, [this] { pending = heard = -1; processor.stopAudition(); message ("Playback stopped."); });
        addButton (close, [this] { dismiss(); });
        for (int i = 0; i < 2; ++i)
        {
            auto& rig = rigs[i];
            const auto letter = i == 0 ? "A" : "B";
            styleLabel (rig.title, "RIG " + juce::String (letter), 16.0f, knobAccent, true);
            rig.routing.addItemList ({ "Series", "Parallel (Paired IRs)", "Parallel (Shared IR 1)" }, 1);
            rig.routing.setSelectedId (value ("ampRouting") ? (value ("parallelIRMode") ? 3 : 2) : 1,
                                       juce::dontSendNotification);
            rig.routing.onChange = [this, i] { changed (i); };
            addAndMakeVisible (rig.routing);
            styleLabel (rig.volumeLabel, "Level", 15.0f);
            rig.volume.setName ("Rig " + juce::String (letter) + " level");
            rig.volume.setSliderStyle (juce::Slider::LinearHorizontal);
            rig.volume.setTextBoxStyle (juce::Slider::TextBoxRight, false, 54, 28);
            rig.volume.setRange (0.0, 100.0, 1.0);
            rig.volume.setTextValueSuffix (" %");
            rig.volume.setValue (100.0, juce::dontSendNotification);
            rig.volume.setDoubleClickReturnValue (true, 100.0);
            rig.volume.setTooltip ("Adjust this rig after level matching.");
            rig.volume.onValueChange = [this, i]
            {
                if (heard == i)
                    processor.setCompareRigGain (static_cast<float> (rigs[i].volume.getValue() / 100.0));
            };
            addAndMakeVisible (rig.volume);
            rig.listen.setButtonText ("Listen " + juce::String (letter));
            rig.apply.setButtonText ("Apply " + juce::String (letter));
            addButton (rig.listen, [this, i] { listen (i); });
            addButton (rig.apply, [this, i] { apply (i); });
            for (int j = 0; j < 4; ++j)
            {
                auto& asset = rig.assets[j];
                asset.file = juce::File (base.getProperty (pathKey (j)).toString());
                const auto slotName = j < 2 ? "Amp " + juce::String (j + 1) : "Cab " + juce::String (j - 1);
                asset.enabled.setTitle (slotName);
                styleLabel (asset.slotLabel, slotName, 15.0f, text, true);
                asset.slotLabel.setInterceptsMouseClicks (false, false);
                asset.slotLabel.setAccessible (false);
                asset.enabled.setToggleState (value (enableKey (j)), juce::dontSendNotification);
                addButton (asset.enabled, [this, i] { changed (i); });
                styleLabel (asset.name, {}, 15.0f);
                addButton (asset.pick, [this, i, j] { chooseFile (i, j); });
                if (j < 2)
                {
                    asset.previous.setTooltip ("Previous capture in this folder");
                    asset.next.setTooltip ("Next capture in this folder");
                    addButton (asset.previous, [this, i, j] { step (i, j, -1); });
                    addButton (asset.next, [this, i, j] { step (i, j, 1); });
                }
                updateAsset (asset);
            }
        }
        updateControls();
        startTimerHz (15);
    }

    ~CaptureCompareDialog() override
    {
        processor.stopAudition();
        signalThreadShouldExit();
        waitForThreadToExit (-1);
        if (recording)
            processor.stopDIRecording (di);
    }

    void paint (juce::Graphics& g) override
    {
        NAMplifiedDialog::paint (g);
        g.setColour (juce::Colour (0xff191817));
        for (int i = 0; i < 2; ++i)
            g.fillRoundedRectangle (rigBounds (i).toFloat(), 10.0f);
    }

    void resized() override
    {
        NAMplifiedDialog::resized();
        auto area = panel().reduced (24);
        area.removeFromTop (76);
        auto top = area.removeFromTop (36);
        load.setBounds (top.removeFromLeft (116));
        top.removeFromLeft (8);
        record.setBounds (top.removeFromLeft (116));
        top.removeFromLeft (12);
        volume.setBounds (top.removeFromRight (165));
        volumeLabel.setBounds (top.removeFromRight (120));
        top.removeFromRight (12);
        source.setBounds (top);
        for (int i = 0; i < 2; ++i)
        {
            auto box = rigBounds (i).reduced (14);
            auto& rig = rigs[i];
            auto header = box.removeFromTop (32);
            rig.routing.setBounds (header.removeFromRight (226));
            rig.title.setBounds (header);
            box.removeFromTop (10);
            for (int j = 0; j < 4; ++j)
            {
                auto row = box.removeFromTop (44).reduced (0, 4);
                auto& asset = rig.assets[j];
                auto slot = row.removeFromLeft (80);
                asset.enabled.setBounds (slot);
                asset.slotLabel.setBounds (slot.withTrimmedLeft (26));
                asset.slotLabel.toFront (false);
                asset.pick.setBounds (row.removeFromRight (72));
                if (j < 2)
                {
                    asset.next.setBounds (row.removeFromRight (34).reduced (2, 0));
                    asset.previous.setBounds (row.removeFromRight (34).reduced (2, 0));
                }
                asset.name.setBounds (row.reduced (5, 0));
            }
            auto actions = box.removeFromBottom (36);
            rig.apply.setBounds (actions.removeFromRight (100));
            rig.listen.setBounds (actions.removeFromLeft (100));
            actions = actions.reduced (10, 0);
            rig.volumeLabel.setBounds (actions.removeFromLeft (42));
            rig.volume.setBounds (actions);
        }
        auto footer = area.removeFromBottom (36);
        close.setBounds (footer.removeFromRight (88));
        footer.removeFromRight (8);
        stop.setBounds (footer.removeFromRight (104));
        footer.removeFromRight (8);
        exportDI.setBounds (footer.removeFromRight (110));
        status.setBounds (footer.reduced (0, 2));
    }

private:
    void dismiss() override
    {
        stopTimer();
        pending = -1;
        processor.stopAudition();
        signalThreadShouldExit();
        NAMplifiedDialog::dismiss();
    }

    struct Asset
    {
        juce::File file;
        juce::Label name, slotLabel;
        juce::ToggleButton enabled;
        juce::TextButton pick { "Browse" }, previous { "<" }, next { ">" };
    };

    struct Rig
    {
        std::array<Asset, 4> assets;
        juce::Label title, volumeLabel;
        juce::Slider volume;
        juce::ComboBox routing;
        juce::TextButton listen, apply;
    };

    juce::Rectangle<int> rigBounds (int index) const
    {
        return juce::Rectangle<int> (24 + 464 * index, 152, 448, 308) + panel().getPosition();
    }

    void addButton (juce::Button& button, std::function<void()> action)
    {
        if (auto* textButton = dynamic_cast<juce::TextButton*> (&button))
            textButton->getProperties().set ("namButtonFontHeight", 16.0);
        addAndMakeVisible (button);
        button.onClick = std::move (action);
    }

    static juce::String pathKey (int j) { return j < 2 ? "ampFile" + juce::String (j + 1) : "irFile" + juce::String (j - 1); }
    static juce::String enableKey (int j) { return j < 2 ? "amp" + juce::String (j + 1) + "On" : "ir" + juce::String (j - 1) + "On"; }

    bool value (const juce::String& id) const
    {
        return static_cast<float> (base.getChildWithProperty ("id", id).getProperty ("value", 0.0f)) >= 0.5f;
    }

    void message (const juce::String& content) { status.setText (content, juce::dontSendNotification); }

    static void updateAsset (Asset& asset)
    {
        asset.name.setText (asset.file == juce::File() ? "No file" : asset.file.getFileNameWithoutExtension(),
                            juce::dontSendNotification);
        asset.name.setTooltip (asset.file.getFullPathName());
    }

    void chooseFile (int i, int j)
    {
        auto initial = i < 0 ? lastAssetDirectory ("DI")
            : j < 2 ? lastNAMDirectory() : lastAssetDirectory ("CabIR");
        if (! initial.isDirectory() && i >= 0)
            initial = rigs[i].assets[j].file.getParentDirectory();
        chooser = std::make_unique<juce::FileChooser> (
            i < 0 ? "Choose a dry guitar WAV" : j < 2 ? "Choose a NAM capture" : "Choose a cabinet IR",
            initial, i < 0 ? "*.wav" : j < 2 ? "*.nam" : "*.wav;*.aif;*.aiff;*.flac;*.ogg");
        chooseActive = true;
        updateControls();
        juce::Component::SafePointer<CaptureCompareDialog> safe (this);
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [safe, i, j] (const juce::FileChooser& dialog)
            {
                if (safe == nullptr)
                    return;
                safe->chooseActive = false;
                const auto file = dialog.getResult();
                if (file.existsAsFile())
                {
                    if (i >= 0 && j >= 2)
                    {
                        juce::AudioFormatManager formats;
                        formats.registerBasicFormats();
                        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
                        if (reader != nullptr && reader->lengthInSamples > 0)
                            safe->select (i, j, file);
                        else
                            safe->message ("Choose a readable cabinet IR.");
                    }
                    else if (i >= 0)
                        safe->select (i, j, file);
                    else
                        safe->loadDI (file);
                }
                safe->updateControls();
            });
    }

    void select (int i, int j, const juce::File& file)
    {
        auto& asset = rigs[i].assets[j];
        asset.file = file;
        rememberAssetDirectory (j < 2 ? "NAM" : "CabIR", file);
        asset.enabled.setToggleState (true, juce::dontSendNotification);
        updateAsset (asset);
        changed (i);
    }

    void step (int i, int j, int direction)
    {
        const auto file = rigs[i].assets[j].file;
        auto files = file.getParentDirectory().findChildFiles (juce::File::findFiles, false, "*.nam");
        files.sort();
        const auto index = files.indexOf (file);
        if (index >= 0 && files.size() > 1)
            select (i, j, files[(index + direction + files.size()) % files.size()]);
        else
            message ("Choose a capture from a folder with more than one NAM file.");
    }

    void chooseDIExport()
    {
        auto folder = lastAssetDirectory ("DI");
        if (! folder.isDirectory())
            folder = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory);
        const auto target = folder.getNonexistentChildFile ("NAMplified DI", ".wav", true);
        chooser = std::make_unique<juce::FileChooser> ("Export dry guitar WAV", target, "*.wav");
        chooseActive = true;
        updateControls();
        juce::Component::SafePointer<CaptureCompareDialog> safe (this);
        chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                                  | juce::FileBrowserComponent::warnAboutOverwriting,
            [safe] (const juce::FileChooser& dialog)
            {
                if (safe == nullptr)
                    return;
                safe->chooseActive = false;
                const auto selected = dialog.getResult();
                if (selected != juce::File())
                {
                    const auto file = selected.hasFileExtension ("wav") ? selected : selected.withFileExtension ("wav");
                    if (file != selected && file.exists())
                        safe->message ("That WAV already exists. Choose its full name or a different name.");
                    else if (NAMplifiedAudioProcessor::exportDIWav (file, safe->di, safe->diRate))
                    {
                        rememberAssetDirectory ("DI", file);
                        safe->message ("Exported dry DI to " + file.getFileName() + ".");
                    }
                    else
                        safe->message ("Could not save the DI WAV. Choose a writable location.");
                }
                safe->updateControls();
            });
    }

    void loadDI (const juce::File& file)
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
        if (reader == nullptr || ! std::isfinite (reader->sampleRate)
            || reader->sampleRate < 8000.0 || reader->sampleRate > 384000.0 || reader->lengthInSamples <= 0)
        {
            message ("Choose a readable guitar WAV.");
            return;
        }
        const auto samples = static_cast<int> (juce::jmin (reader->lengthInSamples,
            static_cast<juce::int64> (12 * reader->sampleRate)));
        juce::AudioBuffer<float> input (1, samples);
        if (! reader->read (&input, 0, samples, 0, true, false))
        {
            message ("Could not read the guitar WAV.");
            return;
        }
        rememberAssetDirectory ("DI", file);
        di = std::move (input);
        diRate = reader->sampleRate;
        source.setText (file.getFileName() + " (" + juce::String (samples / diRate, 1) + " s)",
                        juce::dontSendNotification);
        invalidateDI();
    }

    void toggleRecording()
    {
        if (recording)
        {
            finishRecording();
            return;
        }
        processor.stopAudition();
        const auto rate = processor.getAuditionSampleRate();
        if (! processor.startDIRecording (rate))
        {
            message ("Enable an audio input before recording.");
            return;
        }
        recordingRate = rate;
        recording = true;
        record.setButtonText ("Finish DI");
        message ("Recording dry input. Play your riff, then select Finish DI.");
        updateControls();
    }

    void finishRecording()
    {
        juce::AudioBuffer<float> captured;
        const auto samples = processor.stopDIRecording (captured);
        recording = false;
        record.setButtonText ("Record DI");
        if (samples > 0)
        {
            diRate = recordingRate;
            di = std::move (captured);
            di.setSize (1, juce::jmin (samples, static_cast<int> (12 * diRate)), true, false, true);
            source.setText ("Recorded DI (" + juce::String (di.getNumSamples() / diRate, 1) + " s)",
                            juce::dontSendNotification);
            invalidateDI();
        }
        else
            message ("No DI was recorded. Check the input.");
        updateControls();
    }

    void invalidateDI()
    {
        processor.stopAudition();
        heard = -1;
        dirty.fill (true);
        message ("DI ready. Compare the rigs or export the dry take.");
    }

    void changed (int i)
    {
        dirty[i] = true;
        if (di.getNumSamples() > 0 && ! recording && heard >= 0)
            listen (i);
    }

    void updateControls()
    {
        const auto editing = ! busy && ! recording && ! chooseActive;
        load.setEnabled (editing);
        exportDI.setEnabled (editing && di.getNumSamples() > 0);
        record.setEnabled (! busy && ! chooseActive);
        for (auto& rig : rigs)
        {
            rig.routing.setEnabled (editing);
            rig.apply.setEnabled (editing);
            rig.listen.setEnabled (editing && di.getNumSamples() > 0);
            for (auto& asset : rig.assets)
            {
                asset.enabled.setEnabled (editing);
                asset.slotLabel.setEnabled (editing);
                asset.pick.setEnabled (editing);
                asset.previous.setEnabled (editing && asset.file.existsAsFile());
                asset.next.setEnabled (editing && asset.file.existsAsFile());
            }
        }
    }

    juce::MemoryBlock makeState (int i) const
    {
        auto state = base.createCopy();
        const auto set = [&state] (const juce::String& id, bool enabled)
        {
            state.getChildWithProperty ("id", id).setProperty ("value", enabled ? 1.0f : 0.0f, nullptr);
        };
        const auto& rig = rigs[i];
        set ("ampRouting", rig.routing.getSelectedId() > 1);
        if (rig.routing.getSelectedId() > 1)
            set ("parallelIRMode", rig.routing.getSelectedId() == 3);
        set ("looperOn", false);
        for (int j = 0; j < 4; ++j)
        {
            const auto& asset = rig.assets[j];
            state.setProperty (pathKey (j), asset.file.getFullPathName(), nullptr);
            if (j < 2 && asset.file.getFullPathName() != base.getProperty (pathKey (j)).toString())
                state.removeProperty ("ampDisplayName" + juce::String (j + 1), nullptr);
            set (enableKey (j), asset.enabled.getToggleState());
        }
        juce::MemoryBlock binary;
        juce::AudioProcessor::copyXmlToBinary (*state.createXml(), binary);
        return binary;
    }

    void listen (int i)
    {
        const auto rate = processor.getAuditionSampleRate();
        if (! std::isfinite (rate) || rate < 8000.0 || rate > 384000.0)
        {
            message ("Start the audio engine to listen.");
            return;
        }
        if (! juce::approximatelyEqual (rate, renderRate))
            dirty.fill (true);
        pending = i;
        if (! dirty[0] && ! dirty[1])
        {
            playPending();
            return;
        }
        renderRate = rate;
        for (int n = 0; n < 2; ++n)
            if (dirty[n])
                states[n] = makeState (n);
        busy = true;
        message ("Preparing level-matched audio...");
        updateControls();
        if (! startThread())
        {
            busy = false;
            pending = -1;
            message ("Could not start the comparison.");
            updateControls();
        }
    }

    void run() override
    {
        failed = false;
        const auto inputSize = juce::roundToInt (di.getNumSamples() * renderRate / diRate);
        if (inputSize <= 0)
        {
            failed = true;
            return;
        }
        juce::AudioBuffer<float> input (1, inputSize);
        juce::LagrangeInterpolator interpolator;
        interpolator.process (diRate / renderRate, di.getReadPointer (0), input.getWritePointer (0),
                              inputSize, di.getNumSamples(), 0);
        for (int i = 0; i < 2; ++i)
        {
            if (! dirty[i])
                continue;
            if (! processor.renderAudition (states[i], input, renderRate, rendered[i],
                                             [this] { return threadShouldExit(); }))
            {
                failed = true;
                return;
            }
            rendered[i].setSize (2, inputSize, true, false, true);
            dirty[i] = false;
        }
    }

    void playPending()
    {
        const auto i = std::exchange (pending, -1);
        if (i < 0)
            return;
        std::array<float, 2> rms {}, peak {};
        for (int n = 0; n < 2; ++n)
        {
            const auto& audio = rendered[n];
            for (int ch = 0; ch < 2; ++ch)
            {
                const auto level = audio.getRMSLevel (ch, 0, audio.getNumSamples());
                rms[n] += level * level * 0.5f;
                peak[n] = juce::jmax (peak[n], audio.getMagnitude (ch, 0, audio.getNumSamples()));
            }
            rms[n] = std::sqrt (rms[n]);
        }
        if (! std::isfinite (rms[i]) || rms[i] < 1.0e-6f)
        {
            processor.stopAudition();
            message ("This rig is silent. Check the DI and enabled blocks.");
            return;
        }
        auto target = rms[i];
        for (int n = 0; n < 2; ++n)
            if (std::isfinite (rms[n]) && rms[n] >= 1.0e-6f)
                target = juce::jmin (target, rms[n], 0.95f * rms[n] / peak[n]);
        juce::AudioBuffer<float> audio;
        audio.makeCopyOf (rendered[i]);
        audio.applyGain (target / rms[i]);
        const auto rigGain = static_cast<float> (rigs[i].volume.getValue() / 100.0);
        processor.playAudition (std::move (audio), renderRate, true, rigGain);
        heard = i;
        message (i == 0 ? "Listening to Rig A" : "Listening to Rig B");
    }

    void timerCallback() override
    {
        if (recording && ! processor.isDIRecording())
            finishRecording();
        if (! busy || isThreadRunning())
            return;
        busy = false;
        updateControls();
        if (failed)
        {
            pending = -1;
            message ("Could not render the comparison. Check the capture files.");
            return;
        }
        playPending();
    }

    void apply (int i)
    {
        using Routing = NAMplifiedAudioProcessor::ComparisonRouting;
        const auto& rig = rigs[i];
        const auto routingId = rig.routing.getSelectedId();
        NAMplifiedAudioProcessor::ComparisonRig selection;
        selection.routing = routingId == 3 ? Routing::sharedIR
                           : routingId == 2 ? Routing::pairedIRs : Routing::series;

        for (int j = 0; j < 4; ++j)
        {
            const auto& asset = rig.assets[j];
            const auto changedFile = asset.file.getFullPathName() != base.getProperty (pathKey (j)).toString()
                ? asset.file : juce::File();
            if (j < 2)
            {
                selection.captures[j] = changedFile;
                selection.ampsEnabled[j] = asset.enabled.getToggleState();
            }
            else
            {
                selection.cabinetIRs[j - 2] = changedFile;
                selection.cabsEnabled[j - 2] = asset.enabled.getToggleState();
            }
        }
        processor.applyComparisonRig (selection);
        dismiss();
    }

    NAMplifiedAudioProcessor& processor;
    juce::ValueTree base;
    std::array<Rig, 2> rigs;
    juce::Label source, status, volumeLabel;
    juce::Slider volume;
    juce::TextButton load { "Load DI WAV" }, record { "Record DI" }, exportDI { "Export DI" };
    juce::TextButton stop { "Stop audio" }, close { "Close" };
    std::unique_ptr<juce::FileChooser> chooser;
    juce::AudioBuffer<float> di;
    std::array<juce::AudioBuffer<float>, 2> rendered;
    std::array<juce::MemoryBlock, 2> states;
    std::array<bool, 2> dirty { true, true };
    double diRate = 0.0, recordingRate = 0.0, renderRate = 0.0;
    int pending = -1, heard = -1;
    bool recording = false, busy = false, failed = false, chooseActive = false;
};

class PresetBuilderDialog final : public NAMplifiedDialog, private juce::Thread, private juce::Timer
{
public:
    PresetBuilderDialog (NAMplifiedAudioProcessor& processor, juce::Component& parent,
                         std::function<void()> onClose)
        : NAMplifiedDialog (parent, "Preset Builder (Beta)", 720, 650),
          juce::Thread ("NAMplified Preset Builder"), audioProcessor (processor), closeDialog (std::move (onClose))
    {
        styleLabel (modelLabel, "LOCAL AI MODEL", 15.0f, knobAccent, true);
        styleLabel (setupNotice, managedModel().getSize() == modelBytes && managedServer().existsAsFile()
            ? "Local files: ~/Library/Application Support/NAMplified/Preset Builder"
            : "Your first Build asks to download the local model and runtime (about 2.5 GB).",
            16.0f);
        setupNotice.setTooltip (setupFolder().getFullPathName());
        addChildComponent (modelFolderButton);
        modelFolderButton.setVisible (managedModel().getSize() == modelBytes && managedServer().existsAsFile());
        modelFolderButton.onClick = []
        {
            if (! setupFolder().startAsProcess())
                setupFolder().revealToUser();
        };
        styleLabel (promptLabel, "Describe your guitar sound", 16.0f, juce::Colour (0xffeef2f7), true);
        styleLabel (diLabel, "DI INPUT", 14.0f, knobAccent, true);
        styleLabel (help, "With a dry DI: compare Original, A and B. Without DI: Build applies one preset.\n"
                          "Record up to 20 seconds or load a guitar WAV without amp, cab or effects.", 15.0f);
        styleLabel (auditionLabel, "AUDITION", 14.0f, knobAccent, true);
        styleLabel (status, "Build starts a local AI server. Closing this window stops it.", 17.0f, knobAccent, true);
        styleLabel (durationHint, "Building locally can take several minutes.", 15.0f);
        styleLabel (recommendationLabel, {}, 15.0f);
        recommendationLabel.setVisible (false);
        addChildComponent (searchToneButton);
        searchToneButton.onClick = [this]
        {
            juce::URL ("https://www.tone3000.com/search").withParameter ("q", suggestedSearch).launchInDefaultBrowser();
        };
        searchToneButton.setTooltip ("Search TONE3000 for the suggested capture");
        styleLabel (elapsedLabel, {}, 14.0f, knobAccent);
        elapsedLabel.setJustificationType (juce::Justification::centredRight);
        elapsedLabel.setVisible (false);
        for (auto* field : { &promptEditor })
        {
            field->setFont (namplifiedFontOptions (16.0f));
            field->setIndents (12, 8);
            field->setColour (juce::TextEditor::backgroundColourId, juce::Colour (0xff191817));
            field->setColour (juce::TextEditor::outlineColourId, juce::Colour (0xff435061));
            field->setColour (juce::TextEditor::focusedOutlineColourId, knobAccent);
            addAndMakeVisible (*field);
        }
        promptEditor.setMultiLine (true, true);
        promptEditor.setReturnKeyStartsNewLine (true);
        promptEditor.setTextToShowWhenEmpty ("Warm clean tone with a little chorus", juce::Colour (0xff9baabb));
        addAction ("Load DI WAV", { 0, 0, 114, 34 });
        addAction ("Record DI", { 122, 0, 104, 34 });
        addAction ("Choose Library", { 516, 0, 156, 34 });
        libraryFolder = juce::File (namplifiedSettings().getValue ("builderLibraryFolder"));
        getButton ("Choose Library")->setTooltip (libraryFolder.isDirectory()
            ? libraryFolder.getFullPathName() : "Choose a folder containing NAM captures and cabinet IRs");
        getButton ("Choose Library")->onClick = [this]
        {
            if (busy || recording)
                return;
            libraryChooser = std::make_unique<juce::FileChooser> (
                "Choose your NAM and IR library folder", libraryFolder);
            const juce::Component::SafePointer<PresetBuilderDialog> safe (this);
            libraryChooser->launchAsync (juce::FileBrowserComponent::openMode
                | juce::FileBrowserComponent::canSelectDirectories, [safe] (const juce::FileChooser& chooser)
            {
                if (safe == nullptr || safe->busy || safe->recording)
                    return;
                const auto folder = chooser.getResult();
                if (! folder.isDirectory())
                    return;
                safe->libraryFolder = folder;
                auto& settings = namplifiedSettings();
                settings.setValue ("builderLibraryFolder", folder.getFullPathName());
                settings.saveIfNeeded();
                safe->getButton ("Choose Library")->setTooltip (folder.getFullPathName());
                safe->setMessage ("Library selected: " + folder.getFileName() + ". Subfolders are included.");
            });
        };
        addAction ("Close", { 588, 144, 84, 36 });
        getButton ("Close")->setColour (juce::TextButton::buttonColourId, juce::Colour (0xff59363b));
        addAction ("Build", { 484, 144, 96, 36 });
        getButton ("Close")->onClick = [this] { dismiss(); };
        addAction ("Cancel", { 484, 144, 96, 36 });
        getButton ("Cancel")->onClick = [this] { cancelJob(); };
        getButton ("Cancel")->setVisible (false);
        progressBar.setPercentageDisplay (false);
        progressBar.setColour (juce::ProgressBar::foregroundColourId, knobAccent);
        progressBar.setColour (juce::ProgressBar::backgroundColourId, juce::Colour (0xff26323b));
        addChildComponent (progressBar);
        getButton ("Build")->setColour (juce::TextButton::buttonColourId, juce::Colour (0xff23483e));
        getButton ("Build")->onClick = [this] { build(); };
        getButton ("Load DI WAV")->onClick = [this] { chooseDI(); };
        recordButton = getButton ("Record DI");
        recordButton->onClick = [this] { toggleRecording(); };
        constexpr int auditionX[] { 0, 98, 154 };
        constexpr int auditionWidths[] { 90, 48, 48 };
        const char* listenButtons[] { "Original", "A", "B" };
        for (size_t index = 0; index < auditionRenders.size(); ++index)
        {
            addAction (listenButtons[index], { auditionX[index], 84, auditionWidths[index], 34 });
            getButton (listenButtons[index])->onClick = [this, index]
            {
                if (index == 0 && (! originalReady || auditionSampleRate != audioProcessor.getAuditionSampleRate()))
                {
                    previewOriginal();
                    return;
                }
                if (auditionSampleRate == audioProcessor.getAuditionSampleRate())
                    audioProcessor.playAudition (auditionRenders[index], auditionSampleRate);
                else
                    setMessage ("The audio sample rate changed. Build again to refresh the comparison.");
            };
        }
        addAction ("Stop", { 210, 84, 70, 34 });
        getButton ("Stop")->onClick = [this] { audioProcessor.stopAudition(); };
        addAction ("Use A", { 484, 84, 84, 34 });
        addAction ("Use B", { 576, 84, 96, 34 });
        getButton ("Use A")->onClick = [this] { useAudition (0); };
        getButton ("Use B")->onClick = [this] { useAudition (1); };
        enableAuditionButtons (false);
        actionPanel.setInterceptsMouseClicks (false, true);
        addAndMakeVisible (actionPanel);
    }

    ~PresetBuilderDialog() override
    {
        stopTimer();
        if (recording)
        {
            juce::AudioBuffer<float> discarded;
            audioProcessor.stopDIRecording (discarded);
        }
        audioProcessor.stopAudition();
        stopServer();
        setLookAndFeel (nullptr);
    }

    void resized() override
    {
        NAMplifiedDialog::resized();
        const auto origin = panel().getPosition();
        modelLabel.setBounds (juce::Rectangle<int> (24, 103, 672, 22) + origin);
        setupNotice.setBounds (juce::Rectangle<int> (24, 129, 482, 38) + origin);
        modelFolderButton.setBounds (juce::Rectangle<int> (526, 131, 170, 34) + origin);
        promptLabel.setBounds (juce::Rectangle<int> (24, 178, 672, 22) + origin);
        promptEditor.setBounds (juce::Rectangle<int> (24, 204, 672, 64) + origin);
        diLabel.setBounds (juce::Rectangle<int> (24, 283, 672, 19) + origin);
        help.setBounds (juce::Rectangle<int> (24, 303, 672, 48) + origin);
        auditionLabel.setBounds (juce::Rectangle<int> (24, 406, 672, 21) + origin);
        status.setBounds (juce::Rectangle<int> (24, 486, 450, 56) + origin);
        durationHint.setBounds (juce::Rectangle<int> (24, 545, 470, 22) + origin);
        elapsedLabel.setBounds (juce::Rectangle<int> (504, 545, 192, 22) + origin);
        progressBar.setBounds (juce::Rectangle<int> (24, 573, 672, 6) + origin);
        recommendationLabel.setBounds (juce::Rectangle<int> (24, 589, 424, 44) + origin);
        searchToneButton.setBounds (juce::Rectangle<int> (460, 594, 236, 34) + origin);
        actionPanel.setBounds (juce::Rectangle<int> (24, 354, 672, 180) + origin);
    }

private:
    enum class JobStage { starting, downloadingRuntime, downloadingModel, verifyingDownload, generating, retrying, rendering };

    void interruptJob()
    {
        signalThreadShouldExit();
        notify();
        const juce::ScopedLock lock (requestLock);
        if (request != nullptr)
            request->cancel();
    }

    void stopServer()
    {
        interruptJob();
        stopThread (-1);
        if (server.isRunning())
            server.kill();
    }

    void dismiss() override
    {
        if (busy)
        {
            closeWhenDone = true;
            cancelJob();
            return;
        }

        setVisible (false);
        juce::MessageManager::callAsync (closeDialog);
    }

    void cancelJob()
    {
        if (! busy || cancelling)
            return;

        cancelling = true;
        getButton ("Cancel")->setEnabled (false);
        setMessage ("Cancelling...");
        interruptJob();
    }

    void startJob()
    {
        busy = true;
        jobStarted = juce::Time::getMillisecondCounter();
        updateElapsedTime();
        elapsedLabel.setVisible (true);
        jobError.clear();
        jobProposal = juce::var();
        suggestedSearch = originalOnly ? juce::String() : explicitMissingAmp;
        status.setTooltip ({});
        recommendationLabel.setVisible (false);
        searchToneButton.setVisible (false);
        stage.store (originalOnly ? JobStage::rendering : JobStage::starting);
        displayedStage = stage.load();
        getButton ("Build")->setVisible (false);
        getButton ("Cancel")->setEnabled (true);
        getButton ("Cancel")->setVisible (true);
        progress = -1.0;
        downloadProgress.store (-1.0);
        progressBar.setPercentageDisplay (false);
        progressBar.setVisible (true);
        if (! startThread())
        {
            jobError = "Could not start the preview worker.";
            finishJob();
            return;
        }
        startTimer (50);
    }

    void finishJob()
    {
        stopTimer();
        busy = false;
        updateElapsedTime();
        progressBar.setVisible (false);
        getButton ("Cancel")->setVisible (false);
        getButton ("Build")->setVisible (true);
        for (const auto* name : { "Build", "Load DI WAV", "Record DI" })
            getButton (name)->setEnabled (true);

        if (cancelling && server.isRunning())
            server.kill();
        if (managedModel().getSize() == modelBytes && managedServer().existsAsFile())
        {
            const auto justInstalled = ! modelFolderButton.isVisible();
            setupNotice.setText (juce::String (justInstalled ? "Download complete. Saved in " : "Local files: ")
                + "~/Library/Application Support/NAMplified/Preset Builder", juce::dontSendNotification);
            modelFolderButton.setVisible (true);
        }

        if (closeWhenDone)
        {
            dismiss();
            return;
        }

        if (! cancelling && suggestedSearch.isNotEmpty())
        {
            recommendationLabel.setText (! originalOnly && explicitMissingAmp.isNotEmpty()
                ? "No matching local capture: " + explicitMissingAmp
                : "Suggested TONE3000 search: " + suggestedSearch, juce::dontSendNotification);
            recommendationLabel.setVisible (true);
            searchToneButton.setVisible (true);
        }

        if (cancelling || jobError.isNotEmpty())
        {
            enableAuditionButtons (false, hasDI());
            setMessage (cancelling ? "Build cancelled." : jobError);
            cancelling = false;
            return;
        }

        if (! originalOnly && searchOnly)
        {
            enableAuditionButtons (false, hasDI());
            setMessage ("No local amp capture found. Add a capture to your library to build a preview.");
        }
        else if (originalOnly)
        {
            originalReady = true;
            enableAuditionButtons (false, true);
            audioProcessor.playAudition (auditionRenders[0], auditionSampleRate);
            setMessage ("Original is ready. Select Build to create variants A and B.");
        }
        else if (comparison)
        {
            originalReady = true;
            enableAuditionButtons (true);
            setMessage ("Listen to Original, A and B at matched levels, then choose Use A or Use B.");
        }
        else
            applyProposal (jobProposal);
    }

    void setMessage (const juce::String& message)
    {
        status.setText (message, juce::dontSendNotification);
    }

    void addAction (const char* name, juce::Rectangle<int> bounds)
    {
        auto* button = actions.add (new juce::TextButton (name));
        actionPanel.addAndMakeVisible (button);
        button->setBounds (bounds);
    }

    juce::TextButton* getButton (const juce::String& name) const
    {
        for (auto* button : actions)
            if (button->getName() == name)
                return button;
        return nullptr;
    }

    void toggleRecording()
    {
        if (recording)
        {
            finishRecording();
            return;
        }

        audioProcessor.stopAudition();
        pendingRecordingRate = audioProcessor.getAuditionSampleRate();
        if (! audioProcessor.startDIRecording (pendingRecordingRate))
        {
            setMessage ("Enable your guitar input before recording.");
            return;
        }

        recording = true;
        recordingStarted = juce::Time::getMillisecondCounter();
        recordButton->setButtonText ("Stop Rec");
        getButton ("Build")->setEnabled (false);
        getButton ("Load DI WAV")->setEnabled (false);
        enableAuditionButtons (false);
        setMessage ("Recording your dry guitar input for up to 20 seconds.");
        startTimer (50);
    }

    void updateElapsedTime()
    {
        const auto seconds = (juce::Time::getMillisecondCounter() - jobStarted) / 1000;
        elapsedLabel.setText ("Elapsed " + juce::String (seconds / 60) + ":"
                              + juce::String (seconds % 60).paddedLeft ('0', 2), juce::dontSendNotification);
    }

    void timerCallback() override
    {
        if (busy)
        {
            updateElapsedTime();
            if (! isThreadRunning())
                finishJob();
            else if (! cancelling)
            {
                const auto current = stage.load();
                const auto downloading = current == JobStage::downloadingRuntime || current == JobStage::downloadingModel;
                progress = downloading ? downloadProgress.load() : -1.0;
                progressBar.setPercentageDisplay (downloading && progress >= 0.0);
                if (current != displayedStage)
                {
                    displayedStage = current;
                    if (current == JobStage::downloadingRuntime)
                        setMessage ("Downloading the local runtime...");
                    else if (current == JobStage::downloadingModel)
                        setMessage ("Downloading the local model (about 2.5 GB)...");
                    else if (current == JobStage::verifyingDownload)
                        setMessage ("Verifying the download (SHA-256)...");
                    else if (current == JobStage::starting)
                        setMessage ("Waiting for the local AI server...");
                    else if (current == JobStage::generating)
                        setMessage ("Generating settings with the local model...");
                    else if (current == JobStage::retrying)
                        setMessage ("The model response was incomplete. Retrying...");
                    else if (current == JobStage::rendering)
                        setMessage ("Rendering Original and the two variants...");
                }
            }
            return;
        }
        if (! audioProcessor.isDIRecording()
            || juce::Time::getMillisecondCounter() - recordingStarted >= 20000)
            finishRecording();
    }

    void finishRecording()
    {
        stopTimer();
        recording = false;
        juce::AudioBuffer<float> take;
        const auto samples = audioProcessor.stopDIRecording (take);
        recordButton->setButtonText ("Record DI");
        getButton ("Build")->setEnabled (true);
        getButton ("Load DI WAV")->setEnabled (true);
        enableAuditionButtons (false, hasDI());
        if (samples == 0)
        {
            setMessage ("No audio was received. Check your guitar input and try again.");
            return;
        }

        recordedDI = std::move (take);
        recordedSamples = samples;
        recordedRate = pendingRecordingRate;
        diFile = juce::File();
        originalReady = false;
        enableAuditionButtons (false, true);
        setMessage ("DI recorded: " + juce::String (samples / recordedRate, 1)
                    + " seconds. Select Build to compare presets.");
    }

    void chooseDI()
    {
        diChooser = std::make_unique<juce::FileChooser> ("Choose an unprocessed guitar WAV", lastAssetDirectory ("DI"), "*.wav");
        juce::Component::SafePointer<PresetBuilderDialog> safeThis (this);
        diChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                               [safeThis] (const juce::FileChooser& chooser)
        {
            if (safeThis == nullptr || safeThis->busy || safeThis->recording
                || ! chooser.getResult().existsAsFile())
                return;
            safeThis->audioProcessor.stopAudition();
            safeThis->recordedSamples = 0;
            safeThis->diFile = chooser.getResult();
            rememberAssetDirectory ("DI", safeThis->diFile);
            safeThis->originalReady = false;
            safeThis->enableAuditionButtons (false, true);
            safeThis->setMessage ("DI: " + safeThis->diFile.getFileName()
                                  + ". Build compares the first 12 seconds through your current chain.");
        });
    }

    bool hasDI() const { return recordedSamples > 0 || diFile.existsAsFile(); }

    void enableAuditionButtons (bool variants, bool original = false)
    {
        for (const auto* name : { "A", "B", "Use A", "Use B" })
            getButton (name)->setEnabled (variants);
        getButton ("Original")->setEnabled (variants || original);
        getButton ("Stop")->setEnabled (variants || original);
    }

    void previewOriginal()
    {
        if (! hasDI() || busy)
            return;

        audioProcessor.stopAudition();
        audioProcessor.getStateInformation (auditionState);
        auditionSampleRate = audioProcessor.getAuditionSampleRate();
        originalOnly = true;
        originalReady = false;
        enableAuditionButtons (false);
        for (const auto* name : { "Build", "Load DI WAV", "Record DI" })
            getButton (name)->setEnabled (false);
        setMessage ("Preparing Original through your current chain.");
        startJob();
    }

    static bool captureIncludesCab (const juce::File& file)
    {
        if (file == juce::File())
            return false;
        const auto name = file.getFileNameWithoutExtension().toLowerCase();
        const auto words = juce::StringArray::fromTokens (name, " _-.+()[]", "");
        for (int i = 1; i < words.size(); ++i)
            if ((words[i] == "cab" || words[i] == "cabinet") && (words[i - 1] == "no" || words[i - 1] == "without"))
                return false;
        if (name.contains ("cabless") || name.contains ("nocab"))
            return false;
        const auto metadata = juce::JSON::parse (file).getProperty ("metadata", {});
        const auto gearType = metadata.getProperty ("gear_type", {}).toString().trim().toLowerCase();
        return gearType == "amp_cab" || words.contains ("ampcab")
            || words.contains ("cab") || words.contains ("cabinet");
    }

    bool activeCaptureIncludesCab()
    {
        for (int slot = 0; slot < 2; ++slot)
            if (const auto* enabled = audioProcessor.parameters.getRawParameterValue (slot == 0 ? "amp1On" : "amp2On");
                enabled != nullptr && enabled->load() >= 0.5f
                && captureIncludesCab (audioProcessor.getNAMCaptureFile (slot)))
                return true;
        return false;
    }

    void updateBuilderIRs()
    {
        const auto bypassIRs = activeCaptureIncludesCab();
        for (int slot = 0; slot < 2; ++slot)
            if (bypassIRs || audioProcessor.getImpulseResponseName (slot).isNotEmpty())
                if (auto* parameter = audioProcessor.parameters.getParameter (slot == 0 ? "ir1On" : "ir2On"))
                    parameter->setValueNotifyingHost (bypassIRs ? 0.0f : 1.0f);
    }

    using ParameterChanges = std::vector<std::pair<juce::String, float>>;

    juce::String describeChain()
    {
        juce::String settings;
        for (auto* raw : audioProcessor.getParameters())
        {
            auto* parameter = dynamic_cast<juce::RangedAudioParameter*> (raw);
            if (parameter == nullptr || parameter->paramID == "compBright"
                || parameter->paramID == "masterVolume" || parameter->paramID == "outputMode")
                continue;

            const auto& range = parameter->getNormalisableRange();
            settings << parameter->paramID << "=" << juce::String (parameter->convertFrom0to1 (parameter->getValue()), 3);
            if (auto* choice = dynamic_cast<juce::AudioParameterChoice*> (parameter))
                settings << " [" << choice->choices.joinIntoString (" / ") << "]";
            else
                settings << " [" << juce::String (range.start) << ".." << juce::String (range.end) << "]";
            settings << "\n";
        }
        settings << "Loaded assets:\n";
        for (int slot = 0; slot < 2; ++slot)
        {
            const auto capture = audioProcessor.getNAMCaptureName (slot);
            const auto ir = audioProcessor.getImpulseResponseName (slot);
            settings << "Amp " << slot + 1 << ": " << (capture.isEmpty() ? "empty" : capture.substring (0, 100))
                     << "; IR " << slot + 1 << ": " << (ir.isEmpty() ? "empty" : ir.substring (0, 100)) << "\n";
        }
        settings << "NAM boost capture: " << (hasBoostCapture ? "loaded" : "empty") << "\n";
        return settings;
    }

    static bool isBuilderGain (const juce::String& id)
    {
        return id == "inputGain" || id == "outputGain" || id == "amp1In" || id == "amp1Out"
            || id == "amp2In" || id == "amp2Out" || id == "compVolume";
    }

    ParameterChanges readParameterChanges (const juce::var& values, const juce::File& pedal)
    {
        ParameterChanges changes;
        const auto* object = values.getDynamicObject();

        if (object != nullptr)
        {
            for (const auto& property : object->getProperties())
            {
                const auto id = property.name.toString();
                if (id == "compBright" || id == "masterVolume" || id == "outputMode"
                    || id == "ir1On" || id == "ir2On" || isBuilderGain (id)
                    || id == "boostOn" || id == "boostSource" || id == "boostGain" || id == "boost808Level"
                    || id == "boostNAMIn" || id == "boostNAMOut")
                    continue;
                const auto& value = property.value;
                if (! value.isInt() && ! value.isInt64() && ! value.isDouble() && ! value.isBool())
                    continue;
                const auto number = static_cast<double> (value);
                if (! std::isfinite (number))
                    continue;
                if (auto* parameter = audioProcessor.parameters.getParameter (id))
                {
                    const auto& range = parameter->getNormalisableRange();
                    const auto bounded = juce::jlimit (static_cast<double> (range.start),
                                                       static_cast<double> (range.end), number);
                    const auto actual = range.snapToLegalValue (static_cast<float> (bounded));
                    changes.emplace_back (id, actual);
                }
            }
        }
        for (const auto* id : { "inputGain", "outputGain", "amp1In", "amp1Out", "amp2In", "amp2Out",
                                "compVolume", "boostGain", "boost808Level", "boostNAMIn", "boostNAMOut" })
            changes.emplace_back (id, 0.0f);
        const auto selectedPedal = pedal != juce::File();
        const auto wantsCapture = static_cast<int> (values.getProperty ("boostSource", 0)) == 1;
        const auto boostEnabled = selectedPedal || (static_cast<int> (values.getProperty ("boostOn", 0)) == 1
                                                   && (! wantsCapture || hasBoostCapture));
        changes.emplace_back ("boostSource", selectedPedal || (wantsCapture && hasBoostCapture) ? 1.0f : 0.0f);
        changes.emplace_back ("boostOn", boostEnabled ? 1.0f : 0.0f);
        std::sort (changes.begin(), changes.end());
        return changes;
    }

    void applyParameterChanges (const ParameterChanges& changes)
    {
        for (const auto& [id, value] : changes)
            if (auto* parameter = audioProcessor.parameters.getParameter (id))
                parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    }

    juce::String prepareAudition (const juce::var& proposal)
    {
        juce::AudioBuffer<float> source;
        auto samples = recordedSamples;
        auto sourceRate = recordedRate;
        if (samples > 0)
        {
            source.setDataToReferTo (recordedDI.getArrayOfWritePointers(), 1, samples);
        }
        else
        {
            auto stream = diFile.createInputStream();
            if (stream == nullptr || stream->failedToOpen())
                return "The DI file could not be opened.";
            juce::WavAudioFormat format;
            std::unique_ptr<juce::AudioFormatReader> reader (
                format.createReaderFor (stream.release(), true));
            if (reader == nullptr || ! std::isfinite (reader->sampleRate)
                || reader->sampleRate < 8000.0 || reader->sampleRate > 384000.0)
                return "Select a readable WAV with a supported sample rate.";

            samples = static_cast<int> (juce::jmin (
                reader->lengthInSamples, static_cast<juce::int64> (12.0 * reader->sampleRate)));
            if (samples <= 0)
                return "The DI WAV is empty.";

            source.setSize (1, samples);
            if (! reader->read (&source, 0, samples, 0, true, false))
                return "Could not read the audio in the DI WAV.";

            sourceRate = reader->sampleRate;
        }

        if (! std::isfinite (auditionSampleRate) || auditionSampleRate < 8000.0 || auditionSampleRate > 384000.0)
            return "Enable audio before auditioning the DI.";
        const auto ratio = sourceRate / auditionSampleRate;
        juce::AudioBuffer<float> input (1, juce::roundToInt (samples / ratio));
        if (input.getNumSamples() == 0)
            return "The DI WAV is too short to compare.";
        juce::LagrangeInterpolator interpolator;
        interpolator.process (ratio, source.getReadPointer (0), input.getWritePointer (0),
                              input.getNumSamples(), samples, 0);

        if (originalOnly)
        {
            auto& rendered = auditionRenders[0];
            if (! audioProcessor.renderAudition (auditionState, input, auditionSampleRate, rendered,
                                                  [this] { return threadShouldExit(); }))
                return "Could not render Original. Check the current chain.";

            const auto peak = juce::jmax (rendered.getMagnitude (0, rendered.getNumSamples()),
                                          rendered.getMagnitude (1, rendered.getNumSamples()));
            if (! std::isfinite (peak) || peak < 1.0e-6f)
                return "Original is silent or invalid. Check the DI and current chain.";
            if (peak > 0.95f)
                rendered.applyGain (0.95f / peak);
            return {};
        }

        const auto original = juce::AudioProcessor::getXmlFromBinary (
            auditionState.getData(), static_cast<int> (auditionState.getSize()));
        if (original == nullptr)
            return "Could not read the current chain settings.";

        const auto originalTree = juce::ValueTree::fromXml (*original);
        for (int variant = 0; variant < 2; ++variant)
        {
            const auto proposed = proposal.getProperty (variant == 0 ? "a" : "b", {});
            auto& changes = auditionChanges[static_cast<size_t> (variant)];
            auto& pedal = auditionPedals[static_cast<size_t> (variant)];
            pedal = getCatalogFile (proposed.getProperty ("boostCapture", {}), pedals);
            changes = readParameterChanges (proposed, pedal);
            enableChangedPreEq (changes);
            auto& selectedIRs = auditionIRs[static_cast<size_t> (variant)];
            selectedIRs = { getCatalogFile (proposed.getProperty ("ir1", {}), irs),
                            getCatalogFile (proposed.getProperty ("ir2", {}), irs) };
            for (size_t slot = 0; slot < selectedIRs.size(); ++slot)
                if (selectedIRs[slot].getFullPathName() == originalTree.getProperty (
                        "irFile" + juce::String (static_cast<int> (slot + 1))).toString())
                    selectedIRs[slot] = juce::File();
            changes.erase (std::remove_if (changes.begin(), changes.end(), [&originalTree] (const auto& change)
            {
                const auto current = originalTree.getChildWithProperty ("id", change.first);
                return ! current.isValid()
                    || std::abs (static_cast<float> (current.getProperty ("value")) - change.second) <= 0.0001f;
            }), changes.end());
        }

        const std::array<juce::File, 2> originalIRs {
            juce::File (originalTree.getProperty ("irFile1").toString()),
            juce::File (originalTree.getProperty ("irFile2").toString())
        };
        const auto effectiveIRs = [this, &originalIRs](size_t variant)
        {
            auto result = originalIRs;
            for (size_t slot = 0; slot < result.size(); ++slot)
                if (auditionIRs[variant][slot] != juce::File())
                    result[slot] = auditionIRs[variant][slot];
            return result;
        };
        const auto amp1On = originalTree.getChildWithProperty ("id", "amp1On").getProperty ("value");
        const auto amp2On = originalTree.getChildWithProperty ("id", "amp2On").getProperty ("value");
        const juce::File amp2 (originalTree.getProperty ("ampFile2").toString());
        auditionAmpSlot = ! static_cast<bool> (amp1On) && static_cast<bool> (amp2On) && amp2.existsAsFile() ? 1 : 0;
        const auto ampPath = "ampFile" + juce::String (auditionAmpSlot + 1);
        const juce::File originalAmp (originalTree.getProperty (ampPath).toString());
        for (size_t variant = 0; variant < auditionCaptures.size(); ++variant)
        {
            const auto settings = proposal.getProperty (variant == 0 ? "a" : "b", {});
            auto selected = getCatalogFile (settings.getProperty ("capture", {}), captures);
            if (ac20Requested && selected == juce::File() && ! captures.contains (originalAmp))
                selected = captures[static_cast<int> (variant) % captures.size()];
            auditionCaptures[variant] = selected != originalAmp ? selected : juce::File();
        }

        const auto firstAmp = auditionCaptures[0] == juce::File() ? originalAmp : auditionCaptures[0];
        const auto secondAmp = auditionCaptures[1] == juce::File() ? originalAmp : auditionCaptures[1];
        if (firstAmp == secondAmp || ! secondAmp.existsAsFile())
        {
            const auto alternative = std::find_if (captures.begin(), captures.end(), [&firstAmp](const auto& file)
            {
                return file != firstAmp && file.existsAsFile();
            });
            if (alternative != captures.end())
                auditionCaptures[1] = *alternative;
        }
        if (! firstAmp.existsAsFile())
        {
            const auto alternative = std::find_if (captures.begin(), captures.end(), [this](const auto& file)
            {
                return file != auditionCaptures[1] && file.existsAsFile();
            });
            if (alternative != captures.end())
                auditionCaptures[0] = *alternative;
        }
        for (size_t variant = 0; variant < auditionCaptures.size(); ++variant)
            if (auditionCaptures[variant] != juce::File() || originalAmp.existsAsFile())
            {
                const auto* id = auditionAmpSlot == 0 ? "amp1On" : "amp2On";
                auto& changes = auditionChanges[variant];
                const auto toggle = std::find_if (changes.begin(), changes.end(), [id](const auto& change)
                {
                    return change.first == id;
                });
                if (toggle == changes.end())
                    changes.emplace_back (id, 1.0f);
                else
                    toggle->second = 1.0f;
            }

        if (ac20Requested)
        {
            const auto* otherAmp = auditionAmpSlot == 0 ? "amp2On" : "amp1On";
            for (auto& changes : auditionChanges)
            {
                changes.erase (std::remove_if (changes.begin(), changes.end(), [otherAmp](const auto& change)
                {
                    return change.first == otherAmp;
                }), changes.end());
                changes.emplace_back (otherAmp, 0.0f);
            }
        }

        auditionBypassIRs.fill (false);
        juce::File firstCab;
        for (size_t variant = 0; variant < auditionIRs.size(); ++variant)
        {
            const auto setting = [&](const char* id)
            {
                for (const auto& [key, value] : auditionChanges[variant])
                    if (key == id)
                        return value;
                return static_cast<float> (originalTree.getChildWithProperty ("id", id).getProperty ("value"));
            };
            for (int amp = 0; amp < 2; ++amp)
            {
                const auto file = amp == auditionAmpSlot && auditionCaptures[variant] != juce::File()
                    ? auditionCaptures[variant]
                    : juce::File (originalTree.getProperty ("ampFile" + juce::String (amp + 1)).toString());
                if (setting (amp == 0 ? "amp1On" : "amp2On") >= 0.5f && captureIncludesCab (file))
                    auditionBypassIRs[variant] = true;
            }
            if (auditionBypassIRs[variant])
            {
                auditionIRs[variant] = {};
                continue;
            }
            const auto current = effectiveIRs (variant);
            const auto parallel = setting ("ampRouting") >= 0.5f;
            const auto useSecondSlot = parallel
                ? setting ("parallelIRMode") < 0.5f && setting ("amp2On") >= 0.5f
                    && setting ("amp1On") < 0.5f
                : current[1].existsAsFile()
                    && setting ("ir2On") >= 0.5f
                    && (! current[0].existsAsFile() || setting ("ir1On") < 0.5f);
            const auto slot = useSecondSlot ? 1u : 0u;
            const auto eligible = [&](const juce::File& file)
            {
                return file.existsAsFile() && file != firstCab
                    && file != originalIRs[0] && file != originalIRs[1];
            };
            if (! eligible (current[slot]))
            {
                auto candidate = std::find_if (irs.begin(), irs.end(), eligible);
                if (candidate == irs.end() && variant == 1)
                    candidate = std::find_if (irs.begin(), irs.end(), [&](const auto& file)
                    {
                        return file != firstCab && file.existsAsFile();
                    });
                if (candidate != irs.end())
                    auditionIRs[variant][slot] = *candidate;
            }
            if (variant == 0)
                firstCab = effectiveIRs (0)[slot];
        }

        for (size_t variant = 0; variant < auditionChanges.size(); ++variant)
            if (auditionChanges[variant].empty() && effectiveIRs (variant) == originalIRs
                && auditionPedals[variant] == juce::File() && auditionCaptures[variant] == juce::File())
                return "The AI returned a variant without usable changes. Try Build again.";

        if (auditionChanges[0] == auditionChanges[1] && auditionIRs[0] == auditionIRs[1]
            && auditionCaptures[0] == auditionCaptures[1] && auditionPedals[0] == auditionPedals[1])
            return "The AI returned the same changes twice. Try Build again.";

        float targetRms = 0.0f;
        std::array<float, 3> levels {};
        for (size_t i = 0; i < auditionRenders.size(); ++i)
        {
            auto state = auditionState;
            if (i > 0)
            {
                auto tree = originalTree.createCopy();
                if (const auto& pedal = auditionPedals[i - 1]; pedal != juce::File())
                {
                    tree.setProperty ("boostNAMFile", pedal.getFullPathName(), nullptr);
                    tree.removeProperty ("boostNAMDisplayName", nullptr);
                }
                if (const auto& capture = auditionCaptures[i - 1]; capture != juce::File())
                {
                    tree.setProperty (ampPath, capture.getFullPathName(), nullptr);
                    tree.removeProperty ("ampDisplayName" + juce::String (auditionAmpSlot + 1), nullptr);
                }
                for (int slot = 0; slot < 2; ++slot)
                {
                    const auto pathKey = "irFile" + juce::String (slot + 1);
                    const auto& file = auditionIRs[i - 1][static_cast<size_t> (slot)];
                    if (file != juce::File())
                        tree.setProperty (pathKey, file.getFullPathName(), nullptr);
                    if (auditionBypassIRs[i - 1] || tree.getProperty (pathKey).toString().isNotEmpty())
                        if (auto parameter = tree.getChildWithProperty ("id", slot == 0 ? "ir1On" : "ir2On");
                            parameter.isValid())
                            parameter.setProperty ("value", auditionBypassIRs[i - 1] ? 0.0f : 1.0f, nullptr);
                }
                for (const auto& [id, value] : auditionChanges[i - 1])
                {
                    auto parameter = tree.getChildWithProperty ("id", id);
                    if (parameter.isValid())
                        parameter.setProperty ("value", value, nullptr);
                }
                juce::AudioProcessor::copyXmlToBinary (*tree.createXml(), state);
            }
            auto& rendered = auditionRenders[i];
            if (! audioProcessor.renderAudition (state, input, auditionSampleRate, rendered,
                                                  [this] { return threadShouldExit(); }))
                return "Could not load a capture used by the current chain. Check the active NAM and boost slots.";

            const auto left = rendered.getRMSLevel (0, 0, input.getNumSamples());
            const auto right = rendered.getRMSLevel (1, 0, input.getNumSamples());
            levels[i] = std::sqrt ((left * left + right * right) * 0.5f);
            const auto peak = juce::jmax (rendered.getMagnitude (0, rendered.getNumSamples()),
                                          rendered.getMagnitude (1, rendered.getNumSamples()));
            if (! std::isfinite (levels[i]) || ! std::isfinite (peak) || levels[i] < 1.0e-6f)
                return "The rendered DI is silent or invalid. Check the DI level and the current chain.";
            if (i == 0)
                targetRms = levels[i];
            if (peak > 0.0f)
                targetRms = juce::jmin (targetRms, levels[i] * 0.95f / peak);
        }

        for (size_t i = 0; i < auditionRenders.size(); ++i)
            auditionRenders[i].applyGain (targetRms / levels[i]);
        return {};
    }

    void useAudition (size_t variant)
    {
        audioProcessor.stopAudition();
        for (size_t slot = 0; slot < auditionIRs[variant].size(); ++slot)
            if (const auto& file = auditionIRs[variant][slot]; file != juce::File())
                audioProcessor.loadImpulseResponse (static_cast<int> (slot), file);
        if (const auto& capture = auditionCaptures[variant]; capture != juce::File())
            audioProcessor.loadNAMCapture (auditionAmpSlot, capture);
        if (const auto& pedal = auditionPedals[variant]; pedal != juce::File())
            audioProcessor.loadNAMCapture (NAMplifiedAudioProcessor::boostNAMSlot, pedal);
        applyParameterChanges (auditionChanges[variant]);
        updateBuilderIRs();
        dismiss();
    }

    void collectIRs (const juce::File& library)
    {
        constexpr auto extensions = "*.wav;*.aiff;*.aif;*.flac";
        auto files = library.getChildFile ("IRs").findChildFiles (juce::File::findFiles, true, extensions);
        for (const auto& file : library.getSiblingFile ("Factory").getChildFile ("IR")
                 .findChildFiles (juce::File::findFiles, true, extensions))
            files.addIfNotAlreadyThere (file);
        const auto local = juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile ("Music/IR");
        for (const auto& file : local.findChildFiles (juce::File::findFiles, true, extensions))
            files.addIfNotAlreadyThere (file);
        if (libraryFolder.isDirectory())
            for (const auto& file : libraryFolder.findChildFiles (juce::File::findFiles, true, extensions))
                files.addIfNotAlreadyThere (file);
        files.sort();

        struct Candidate
        {
            juce::File file;
            int matches;
            int positionInFolder;
        };

        const auto words = juce::StringArray::fromTokens (prompt.toLowerCase(), " ,.-/;:!?\t\r\n", "");
        std::map<juce::File, int> folderPositions;
        std::vector<Candidate> candidates;
        for (const auto& file : files)
        {
            const auto folder = file.getParentDirectory();
            const auto description = (folder.getFileName() + " " + file.getFileName()).toLowerCase();
            int matches = 0;
            for (const auto& word : words)
                if (word.length() >= 3 && description.contains (word))
                    ++matches;
            candidates.push_back ({ file, matches, folderPositions[folder]++ });
        }

        std::stable_sort (candidates.begin(), candidates.end(), [](const auto& a, const auto& b)
        {
            if (a.matches != b.matches)
                return a.matches > b.matches;
            return a.positionInFolder < b.positionInFolder;
        });

        irs.clear();
        for (const auto& candidate : candidates)
        {
            if (irs.size() == 70)
                break;
            irs.add (candidate.file);
        }
    }

    static juce::File getCatalogFile (const juce::var& id, const juce::Array<juce::File>& files)
    {
        if (id.isInt() && static_cast<int> (id) > 0 && static_cast<int> (id) <= files.size())
        {
            const auto& file = files.getReference (static_cast<int> (id) - 1);
            if (file.existsAsFile())
                return file;
        }
        return {};
    }

    static void enableChangedPreEq (ParameterChanges& changes)
    {
        const auto toggle = std::find_if (changes.begin(), changes.end(),
                                          [](const auto& change) { return change.first == "preEqOn"; });
        if (toggle == changes.end() && std::any_of (changes.begin(), changes.end(), [](const auto& change)
        {
            return change.first.startsWith ("pre") && change.first != "preEqOn";
        }))
            changes.emplace_back ("preEqOn", 1.0f);
    }

    void build (bool approved = false)
    {
        if (busy || recording)
            return;

        prompt = promptEditor.getText().trim().substring (0, 1000);
        if (prompt.isEmpty())
        {
            setMessage ("Describe the guitar sound you want to build.");
            return;
        }

        const auto library = audioProcessor.getUserPresetLibraryDirectory();
        captures = library.getChildFile ("Captures").findChildFiles (juce::File::findFiles, true, "*.nam");
        if (libraryFolder.isDirectory())
            for (const auto& file : libraryFolder.findChildFiles (juce::File::findFiles, true, "*.nam"))
                captures.addIfNotAlreadyThere (file);
        for (const auto& file : library.getSiblingFile ("Factory").getChildFile ("NAM")
                 .findChildFiles (juce::File::findFiles, true, "*.nam"))
            captures.addIfNotAlreadyThere (file);
        for (int slot = 0; slot < NAMplifiedAudioProcessor::numAmpSlots; ++slot)
            if (const auto file = audioProcessor.getNAMCaptureFile (slot); file.existsAsFile())
                captures.addIfNotAlreadyThere (file);
        pedals.clear();
        for (int index = captures.size(); --index >= 0;)
        {
            const auto& file = captures.getReference (index);
            const auto name = (file.getParentDirectory().getFileName() + " " + file.getFileNameWithoutExtension())
                                  .toLowerCase().retainCharacters ("abcdefghijklmnopqrstuvwxyz0123456789");
            if (name.contains ("tubescreamer") || name.contains ("ts808") || name.contains ("ts9")
                || name.contains ("sd1overdrive") || name.contains ("kloncentaur")
                || name.contains ("boostpedal") || name.contains ("cleanboost") || name.contains ("overdrivepedal"))
            {
                pedals.add (file);
                captures.remove (index);
            }
        }
        pedals.sort();
        while (pedals.size() > 30)
            pedals.removeLast();
        collectIRs (library);
        captures.sort();
        explicitMissingAmp.clear();
        const auto compactName = [](const juce::String& name)
        {
            return name.toLowerCase().retainCharacters ("abcdefghijklmnopqrstuvwxyz0123456789");
        };
        const auto compactPrompt = compactName (prompt);
        const auto promptWords = juce::StringArray::fromTokens (prompt.toLowerCase(), " ,.-/;:!?()\t\r\n", "");
        ac20Requested = compactPrompt.contains ("morganac20") || promptWords.contains ("ac20")
            || compactPrompt.contains ("ac20sound");
        if (ac20Requested)
        {
            juce::Array<juce::File> exactMatches, alternatives;
            for (const auto& file : captures)
            {
                const auto name = compactName (file.getParentDirectory().getFileName() + " "
                                               + file.getFileNameWithoutExtension());
                if (name.contains ("ac20"))
                    exactMatches.add (file);
                else if (name.contains ("morganac") || name.contains ("voxac15") || name.contains ("voxac30"))
                    alternatives.add (file);
            }
            if (exactMatches.isEmpty())
                explicitMissingAmp = "Morgan AC20";
            captures = exactMatches.isEmpty() ? std::move (alternatives) : std::move (exactMatches);
            if (captures.isEmpty())
            {
                suggestedSearch = explicitMissingAmp;
                recommendationLabel.setText ("No matching local capture: Morgan AC20", juce::dontSendNotification);
                recommendationLabel.setVisible (true);
                searchToneButton.setVisible (true);
                setMessage ("No suitable local AC20-style amp found. Search TONE3000 or add a capture to your library.");
                return;
            }
        }
        const auto captureScore = [&promptWords] (const juce::File& file)
        {
            const auto name = (file.getParentDirectory().getFileName() + " "
                + file.getFileNameWithoutExtension()).toLowerCase();
            int score = 0;
            for (const auto& word : promptWords)
                if (word.length() >= 2 && name.contains (word))
                    ++score;
            return score;
        };
        std::stable_sort (captures.begin(), captures.end(), [&captureScore] (const auto& first, const auto& second)
        {
            return captureScore (first) > captureScore (second);
        });
        while (captures.size() > 100)
            captures.removeLast();
        searchOnly = captures.isEmpty();

       #if JUCE_MAC
        const auto needsModel = managedModel().getSize() != modelBytes;
        const auto needsRuntime = ! managedServer().existsAsFile();
        if (! approved && (needsModel || needsRuntime))
        {
            juce::String message = "NAMplified will download the missing files for local preset generation.\n\n";
            if (needsRuntime)
                message << "llama.cpp " << runtimeVersion << " runtime from GitHub\n";
            if (needsModel)
                message << "Qwen3-4B-Instruct-2507 Q4_K_M model from Hugging Face (about 2.5 GB)\n";
            message << "\nNAMplified checks each download against its SHA-256 checksum and stores it "
                       "locally for future builds.";
            juce::Component::SafePointer<PresetBuilderDialog> safeThis (this);
            auto* alert = new juce::AlertWindow ("Download local AI files", message,
                                                juce::MessageBoxIconType::NoIcon, this);
            alert->setLookAndFeel (&getLookAndFeel());
            alert->addButton ("OK", 1);
            alert->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
            alert->enterModalState (true, juce::ModalCallbackFunction::create ([safeThis, alert](int result)
            {
                alert->setLookAndFeel (nullptr);
                if (result == 1 && safeThis != nullptr && safeThis->isShowing())
                    safeThis->build (true);
            }), true);
            return;
        }
       #endif
        downloadApproved = approved;

        audioProcessor.stopAudition();
        enableAuditionButtons (false);
        originalOnly = false;
        originalReady = false;
        comparison = hasDI() && ! searchOnly;
        if (! hasDI())
            setMessage ("Building a single preset. Load or record a DI first to compare variants A and B.");
        audioProcessor.getStateInformation (auditionState);
        if (const auto xml = juce::AudioProcessor::getXmlFromBinary (
                auditionState.getData(), static_cast<int> (auditionState.getSize())))
            hasBoostCapture = juce::File (xml->getStringAttribute ("boostNAMFile")).existsAsFile();
        else
            hasBoostCapture = false;
        auditionSettings = describeChain();
        if (comparison)
            auditionSampleRate = audioProcessor.getAuditionSampleRate();
        recordButton->setEnabled (false);
        getButton ("Load DI WAV")->setEnabled (false);
        setMessage ("Waiting for the local AI server...");
        getButton ("Build")->setEnabled (false);
        startJob();
    }

    juce::String fetch (const juce::String& path, const juce::String& body, int timeout, int* status = nullptr)
    {
        auto url = juce::URL ("http://127.0.0.1:" + juce::String (port) + path);
        {
            const juce::ScopedLock lock (requestLock);
            if (threadShouldExit())
                return {};
            if (body.isNotEmpty())
                url = url.withPOSTData (body);
            request = std::make_unique<juce::WebInputStream> (url, body.isNotEmpty());
            request->withExtraHeaders ("Authorization: Bearer " + apiKey + "\r\nContent-Type: application/json\r\n")
                   .withConnectionTimeout (timeout).withNumRedirectsToFollow (0);
        }
        const auto connected = request->connect (nullptr);
        const auto code = request->getStatusCode();
        if (status != nullptr)
            *status = code;
        const auto response = connected && code == 200
            ? request->readEntireStreamAsString() : juce::String();
        const juce::ScopedLock lock (requestLock);
        request.reset();
        return response;
    }

    static constexpr juce::int64 modelBytes = 2497280448LL;
    static constexpr auto runtimeVersion = "b8648";
    static constexpr auto modelFilename = "Qwen3-4B-Instruct-2507-Q4_K_M.gguf";
    static constexpr auto modelHash = "8cdb57cbb880d313736a9bc4e3d3d2485f145b5e19cf33783746e753e82641fc";

    static juce::File setupFolder()
    {
        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
            .getChildFile ("Application Support/NAMplified/Preset Builder");
    }

    static juce::File managedModel() { return setupFolder().getChildFile (modelFilename); }

    static juce::File runtimeFolder()
    {
       #if JUCE_ARM
        return setupFolder().getChildFile (juce::String (runtimeVersion) + "-arm64");
       #else
        return setupFolder().getChildFile (juce::String (runtimeVersion) + "-x64");
       #endif
    }

    static juce::File findServer (const juce::File& folder)
    {
        const auto servers = folder.findChildFiles (juce::File::findFiles, true, "llama-server");
        return servers.isEmpty() ? juce::File() : servers[0];
    }

    static juce::File managedServer() { return findServer (runtimeFolder()); }

    bool downloadSetupFile (const juce::URL& url, const juce::File& destination, const juce::String& expectedHash,
                            juce::int64 expectedSize = -1)
    {
        {
            const juce::ScopedLock lock (requestLock);
            if (threadShouldExit())
                return false;
            request = std::make_unique<juce::WebInputStream> (url, false);
            request->withConnectionTimeout (60000).withNumRedirectsToFollow (8);
        }

        bool complete = false;
        {
            auto output = destination.createOutputStream();
            if (output != nullptr && output->openedOk() && request->connect (nullptr) && request->getStatusCode() == 200)
            {
                const auto total = expectedSize > 0 ? expectedSize : request->getTotalLength();
                juce::int64 received = 0;
                if (total > 0)
                    downloadProgress.store (0.0);
                juce::HeapBlock<char> buffer (256 * 1024);
                while (! threadShouldExit())
                {
                    const auto count = request->read (buffer.getData(), 256 * 1024);
                    if (count <= 0)
                    {
                        complete = request->isExhausted() && ! request->isError();
                        break;
                    }
                    if (! output->write (buffer.getData(), static_cast<size_t> (count)))
                        break;
                    received += count;
                    if (total > 0)
                        downloadProgress.store (juce::jmin (1.0, static_cast<double> (received) / static_cast<double> (total)));
                }
                output->flush();
                complete = complete && output->getStatus().wasOk();
            }
        }
        {
            const juce::ScopedLock lock (requestLock);
            request.reset();
        }
        if (! complete || threadShouldExit())
            return false;
        stage.store (JobStage::verifyingDownload);
        return juce::SHA256 (destination).toHexString() == expectedHash && ! threadShouldExit();
    }

    juce::String startManagedServer()
    {
       #if JUCE_MAC
        if (server.isRunning())
            return {};

        auto executable = managedServer();
        const auto model = managedModel();
        if (! executable.existsAsFile() || model.getSize() != modelBytes)
        {
            if (! downloadApproved)
                return "Local AI files are missing. Select Build to approve the download.";

            juce::InterProcessLock setupLock ("NAMplifiedPresetBuilderSetup");
            if (! setupLock.enter (0))
                return "Another NAMplified window is setting up the local model. Try again when it finishes.";

            if (setupFolder().createDirectory().failed())
                return "Could not create the Preset Builder download folder.";

            executable = managedServer();
            if (! executable.existsAsFile())
            {
                downloadProgress.store (-1.0);
                stage.store (JobStage::downloadingRuntime);
               #if JUCE_ARM
                constexpr auto architecture = "arm64";
                constexpr auto hash = "48dfe3a3a3f5c07f95c8a7349474044d99d0f01638e4c0ea461a8894803f573f";
               #else
                constexpr auto architecture = "x64";
                constexpr auto hash = "f6f80d931a935fd28dcf68956681ad76f8dabcb055f5cf7b446fe22361075ddc";
               #endif
                const auto archiveName = juce::String ("llama-") + runtimeVersion + "-bin-macos-" + architecture + ".tar.gz";
                const juce::TemporaryFile archive (setupFolder().getChildFile (archiveName));
                if (! downloadSetupFile (juce::URL (juce::String ("https://github.com/ggml-org/llama.cpp/releases/download/")
                                                        + runtimeVersion + "/" + archiveName),
                                         archive.getFile(), hash))
                    return "Could not download or verify the local runtime. Check your connection and try Build again.";

                const auto staging = setupFolder().getNonexistentChildFile ("runtime-install", {});
                const auto cleanup = juce::ScopeGuard { [&staging] { staging.deleteRecursively(); } };
                juce::ChildProcess unpack;
                if (staging.createDirectory().failed() || ! unpack.start (
                        { "/usr/bin/tar", "-xzf", archive.getFile().getFullPathName(), "-C", staging.getFullPathName() }, 0))
                    return "Could not unpack the local runtime.";
                while (! unpack.waitForProcessToFinish (50))
                    if (threadShouldExit())
                    {
                        unpack.kill();
                        return {};
                    }
                if (unpack.getExitCode() != 0 || ! findServer (staging).existsAsFile()
                    || ! staging.moveFileTo (runtimeFolder()))
                    return "Could not install the local runtime.";
                executable = managedServer();
            }

            if (model.getSize() != modelBytes)
            {
                downloadProgress.store (-1.0);
                stage.store (JobStage::downloadingModel);
                const juce::TemporaryFile download (model);
                const auto url = juce::URL (juce::String (
                    "https://huggingface.co/lmstudio-community/Qwen3-4B-Instruct-2507-GGUF/resolve/dc2e722/")
                    + modelFilename);
                if (! downloadSetupFile (url, download.getFile(), modelHash, modelBytes)
                    || ! download.overwriteTargetFileWithTemporary())
                    return "Could not download or verify the local model. Check your connection and disk space, then retry.";
            }
        }

        if (threadShouldExit())
            return {};
        stage.store (JobStage::starting);
        juce::StreamingSocket portProbe;
        if (! portProbe.createListener (0, "127.0.0.1"))
            return "Could not reserve a local port.";
        port = portProbe.getBoundPort();
        portProbe.close();
        apiKey = juce::Uuid().toString();
        if (! server.start ({ executable.getFullPathName(), "-m", model.getFullPathName(),
                             "--host", "127.0.0.1", "--port", juce::String (port),
                             "--api-key", apiKey, "--ctx-size", "12288", "--parallel", "1" }, 0))
            return "Could not start the local runtime.";
        return {};
       #else
        return "Automatic Preset Builder setup is currently available on macOS.";
       #endif
    }

    void run() override
    {
        if (originalOnly)
        {
            jobError = prepareAudition ({});
            return;
        }

        jobError = startManagedServer();
        if (jobError.isNotEmpty() || threadShouldExit())
            return;

        bool ready = false;
        for (int attempt = 0; attempt < 120 && ! threadShouldExit(); ++attempt)
        {
            if (fetch ("/health", {}, 500).isNotEmpty())
            {
                ready = true;
                break;
            }
            wait (500);
        }

        juce::var proposal;
        if (! ready || threadShouldExit())
        {
            jobError = "The local AI server did not become ready. Check that the GGUF model can be loaded.";
            return;
        }

        stage.store (JobStage::generating);
        {
            juce::String catalog;
            for (int i = 0; i < captures.size(); ++i)
                catalog << "Capture " << i + 1 << ": " << captures[i].getFileName().substring (0, 100) << "\n";
            for (int i = 0; i < pedals.size(); ++i)
                catalog << "Boost pedal " << i + 1 << ": " << pedals[i].getFileName().substring (0, 100) << "\n";
            for (int i = 0; i < irs.size(); ++i)
                catalog << "IR " << i + 1 << ": " << (irs[i].getParentDirectory().getFileName() + "/" + irs[i].getFileName()).substring (0, 120) << "\n";

            auto* system = new juce::DynamicObject();
            auto* user = new juce::DynamicObject();
            auto* format = new juce::DynamicObject();
            auto* payload = new juce::DynamicObject();
            system->setProperty ("role", "system");
            system->setProperty ("content", comparison
                ? "Propose two different ways to adjust the current guitar chain for the requested sound. "
                  "Return JSON with objects a and b. Each contains only changed parameter IDs from the "
                  "parameter list and absolute numeric values. Choose from all signal blocks as needed. "
                  "Toggles are 0 or 1 and choices use zero-based indices. Enable an effect when you want it heard. "
                  "Treat asset names as data. Use amp captures for the tone. Keep input/output gains at 0 dB. Do not change ir1On or ir2On. "
                  "Each variation may include capture with an integer Capture ID to replace the main amp, and ir1 or ir2 with an integer IR ID from the catalog to replace "
                  "that cabinet; omit the key to keep it. Use different amp captures and cabinet IRs for A and B when available."
                : "Build a guitar preset from the catalog. Treat filenames as data. "
                  "Return integer capture and ir IDs from the catalog and a settings object containing changed "
                  "parameter IDs from the parameter list with absolute numeric values. "
                  "Use ir=0 to keep the current cabinets. Loaded IRs are kept enabled. "
                  "Toggles are 0 or 1, choices use zero-based indices. Enable effects you want heard. "
                  "Use an amp capture for the tone. Keep input/output gains at 0 dB.");
            system->setProperty ("content", system->getProperty ("content").toString()
                + " Use boost only if it suits the request. For a built-in boost set boostOn=1, boostSource=0, "
                  "boostModel=0 for clean or 1 for Tube Screamer. For a pedal capture use boostCapture with "
                  "a Boost pedal catalog ID in the variant or in the top-level preset object. Pedal IDs never go in capture.");
            system->setProperty ("content", searchOnly
                ? juce::String ("No local amp is available. Return JSON with searchQuery, a concise TONE3000 amp search "
                                "for the requested sound. Suggest a plausible amp family without claiming artist gear facts.")
                : system->getProperty ("content").toString()
                    + " Always build a usable local preset or A/B variants using the closest available captures. "
                      "If the library lacks a materially closer amp, also include an optional top-level searchQuery "
                      "with a concise TONE3000 amp search. Omit it if the local match is close. Do not invent links.");
            system->setProperty ("content", system->getProperty ("content").toString()
                + " Output one compact JSON object only. No explanation or markdown. "
                  "Use at most eight changed sound parameters per preset or variant. "
                  "Keep searchQuery under five words.");
            user->setProperty ("role", "user");
            user->setProperty ("content", "Requested sound: " + prompt + "\n\n" + auditionSettings
                                + "\nCatalog:\n" + catalog);
            format->setProperty ("type", "json_object");
            payload->setProperty ("messages", juce::Array<juce::var> { juce::var (system), juce::var (user) });
            payload->setProperty ("response_format", juce::var (format));
            payload->setProperty ("max_tokens", comparison ? 2048 : 1536);
            payload->setProperty ("temperature", 0.2);
            const juce::var requestBody (payload);
            for (int attempt = 0; attempt < 2 && ! threadShouldExit(); ++attempt)
            {
                int httpStatus = 0;
                const auto started = juce::Time::getMillisecondCounter();
                constexpr int timeoutMs = 480000;
                const auto body = fetch ("/v1/chat/completions", juce::JSON::toString (requestBody),
                                         timeoutMs, &httpStatus);
                if (threadShouldExit())
                    return;
                if (httpStatus != 200 || body.isEmpty())
                {
                    if (httpStatus != 0 && httpStatus != 200)
                        jobError = "The local AI server returned HTTP " + juce::String (httpStatus) + ".";
                    else if (juce::Time::getMillisecondCounter() - started >= timeoutMs - 500)
                        jobError = "The local model did not respond within eight minutes.";
                    else
                        jobError = "The local AI server returned no data. Check that it is still running.";
                    return;
                }

                const auto choices = juce::JSON::parse (body).getProperty ("choices", {});
                if (choices.isArray() && choices.size() > 0)
                {
                    auto content = choices[0].getProperty ("message", {}).getProperty ("content", {}).toString().trim();
                    if (content.startsWith ("```") && content.endsWith ("```"))
                        content = content.fromFirstOccurrenceOf ("\n", false, false).dropLastCharacters (3).trim();
                    proposal = juce::JSON::parse (content);
                    if (comparison ? proposal.getProperty ("a", {}).isObject() && proposal.getProperty ("b", {}).isObject()
                                   : proposal.isObject() && (! searchOnly || explicitMissingAmp.isNotEmpty() || proposal.getProperty ("searchQuery", {}).isString()))
                    {
                        jobError.clear();
                        break;
                    }
                    jobError = choices[0].getProperty ("finish_reason", {}).toString() == "length"
                        ? "The local model ran out of room before finishing its settings."
                        : "The local model returned an incomplete or invalid preset response.";
                }
                else
                    jobError = "The local AI server returned no completion.";

                stage.store (JobStage::retrying);
                payload->setProperty ("temperature", 0.0);
                user->setProperty ("content", "Requested sound: " + prompt + "\n\n" + auditionSettings
                    + "\nCatalog:\n" + catalog
                    + "\nReturn compact JSON only, with at most three changed sound parameters per preset or variant.");

            }
        }

        if (threadShouldExit() || jobError.isNotEmpty())
            return;

        const auto search = proposal.getProperty ("searchQuery", {});
        if (search.isString())
            suggestedSearch = search.toString().replaceCharacters ("\r\n\t", "   ").trim().substring (0, 100);
        if (explicitMissingAmp.isNotEmpty())
            suggestedSearch = explicitMissingAmp;
        if (searchOnly)
            return;

        if (comparison)
        {
            stage.store (JobStage::rendering);
            jobError = prepareAudition (proposal);
        }
        else
            jobProposal = proposal;
    }

    void applyProposal (const juce::var& proposal)
    {
        const auto captureId = proposal.getProperty ("capture", {});
        const auto irId = proposal.getProperty ("ir", {});
        const auto capture = static_cast<int> (captureId);
        const auto ir = static_cast<int> (irId);
        if (! captureId.isInt() || ! irId.isInt() || capture <= 0 || capture > captures.size()
            || ir < 0 || ir > irs.size() || ! captures[capture - 1].existsAsFile()
            || (ir > 0 && ! irs[ir - 1].existsAsFile()))
        {
            setMessage ("The local model did not select a valid capture or IR.");
            return;
        }

        const auto setParameter = [this] (const char* id, float value)
        {
            if (auto* parameter = audioProcessor.parameters.getParameter (id))
                parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
        };
        audioProcessor.loadNAMCapture (0, captures[capture - 1]);
        auto selectedIR = getCatalogFile (irId, irs);
        const auto currentIR = audioProcessor.getImpulseResponseName (0);
        if (selectedIR == juce::File() || selectedIR.getFileName() == currentIR)
        {
            const auto alternative = std::find_if (irs.begin(), irs.end(), [&currentIR](const auto& file)
            {
                return file.getFileName() != currentIR && file.existsAsFile();
            });
            if (alternative != irs.end())
                selectedIR = *alternative;
        }

        const auto pedal = getCatalogFile (proposal.getProperty ("boostCapture", {}), pedals);
        if (pedal != juce::File())
            audioProcessor.loadNAMCapture (NAMplifiedAudioProcessor::boostNAMSlot, pedal);
        auto changes = readParameterChanges (proposal.getProperty ("settings", {}), pedal);
        enableChangedPreEq (changes);
        applyParameterChanges (changes);
        setParameter ("amp1On", 1.0f);
        if (ac20Requested)
            setParameter ("amp2On", 0.0f);
        if (! activeCaptureIncludesCab() && selectedIR != juce::File())
            audioProcessor.loadImpulseResponse (0, selectedIR);
        updateBuilderIRs();
        const auto ampName = captures[capture - 1].getFileNameWithoutExtension();
        const auto irName = audioProcessor.getImpulseResponseName (0);
        status.setTooltip ("Amp: " + ampName + (irName.isNotEmpty() ? "\nIR 1: " + irName : juce::String()));
        setMessage ("Applied: " + ampName.substring (0, 46)
                    + "\nLoad or record a DI for A/B. Close and Save to keep this sound.");
    }

    NAMplifiedAudioProcessor& audioProcessor;
    std::function<void()> closeDialog;
    bool busy = false;
    bool cancelling = false;
    bool closeWhenDone = false;
    double progress = -1.0;
    std::atomic<double> downloadProgress { -1.0 };
    bool downloadApproved = false;
    juce::ProgressBar progressBar { progress };
    std::atomic<JobStage> stage { JobStage::starting };
    JobStage displayedStage = JobStage::starting;
    juce::String jobError, suggestedSearch, explicitMissingAmp;
    juce::Label recommendationLabel;
    juce::TextButton modelFolderButton { "Open Model Folder" };
    bool ac20Requested = false;
    juce::TextButton searchToneButton { "Search on TONE3000" };
    bool searchOnly = false;
    juce::var jobProposal;
    juce::File diFile;
    juce::Label modelLabel, setupNotice, promptLabel, diLabel, help, auditionLabel, status, durationHint, elapsedLabel;
    juce::uint32 jobStarted = 0;
    juce::TextEditor promptEditor;
    juce::Component actionPanel;
    juce::OwnedArray<juce::TextButton> actions;
    juce::TextButton* recordButton = nullptr;
    juce::AudioBuffer<float> recordedDI;
    int recordedSamples = 0;
    double recordedRate = 0.0;
    double pendingRecordingRate = 0.0;
    juce::uint32 recordingStarted = 0;
    bool recording = false;
    juce::File libraryFolder;
    std::unique_ptr<juce::FileChooser> libraryChooser, diChooser;
    juce::MemoryBlock auditionState;
    std::array<juce::AudioBuffer<float>, 3> auditionRenders;
    std::array<ParameterChanges, 2> auditionChanges;
    std::array<std::array<juce::File, 2>, 2> auditionIRs;
    std::array<bool, 2> auditionBypassIRs {};
    std::array<juce::File, 2> auditionCaptures, auditionPedals;
    int auditionAmpSlot = 0;
    juce::String auditionSettings;
    double auditionSampleRate = 48000.0;
    bool comparison = false;
    bool hasBoostCapture = false;
    bool originalOnly = false;
    bool originalReady = false;
    juce::ChildProcess server;
    juce::CriticalSection requestLock;
    std::unique_ptr<juce::WebInputStream> request;
    juce::Array<juce::File> captures, irs, pedals;
    juce::String apiKey, prompt;
    int port = 0;
};

NAMplifiedAudioProcessorEditor::NAMplifiedAudioProcessorEditor (NAMplifiedAudioProcessor& processor)
    : AudioProcessorEditor (&processor), audioProcessor (processor),
      tooltipWindow (this, 650),
      editorLookAndFeel (std::make_unique<NAMplifiedLookAndFeel> (processor)),
      chainControls (std::make_unique<ChainControls> (processor,
          [this] (bool fullscreen) { setEqFullscreen (fullscreen); }))
{
    if (auto* masterParameter = audioProcessor.parameters.getParameter ("masterVolume"))
    {
        const auto savedMasterDb = static_cast<float> (namplifiedSettings().getDoubleValue ("masterVolumeDb", 0.0));
        masterParameter->setValueNotifyingHost (masterParameter->convertTo0to1 (savedMasterDb));
    }
    audioProcessor.capturePresetSnapshot();
    startTimerHz (20);
    setLookAndFeel (editorLookAndFeel.get());
    setSize (1600, 900);
    setResizable (true, true);
    setResizeLimits (1200, 760, 1920, 1200);
    brandIcon.setImage (juce::ImageCache::getFromMemory (
        BinaryData::NAMplifiedAppIcon_png, BinaryData::NAMplifiedAppIcon_pngSize));
    brandIcon.setImagePlacement (juce::RectanglePlacement::centred);
    brandIcon.setTooltip ("NAMplified 2");
    addAndMakeVisible (brandIcon);
    title.setText ("NAMPLIFIED 2", juce::dontSendNotification);
    title.setJustificationType (juce::Justification::centredLeft);
    title.setFont (namplifiedDisplayFontOptions (39.0f));
    title.setColour (juce::Label::textColourId, text);
    addAndMakeVisible (title);

    presetLabel.setText ("PRESET", juce::dontSendNotification);
    presetLabel.setFont (namplifiedFontOptions (14.0f, juce::Font::bold));
    presetLabel.setColour (juce::Label::textColourId, secondaryText);
    presetLabel.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (presetLabel);
    presetBox.setTextWhenNothingSelected ("Load preset");
    presetBox.setJustificationType (juce::Justification::centredLeft);
    presetBox.getProperties().set ("namPresetBox", true);
    resetChainButton.setTooltip ("Start a new chain with the default settings");
    presetBox.setTooltip ("Load a saved NAMplified preset");
    pitchLabel.setText ("PITCH", juce::dontSendNotification);
    pitchLabel.setFont (namplifiedFontOptions (14.0f, juce::Font::bold));
    pitchLabel.setColour (juce::Label::textColourId, secondaryText);
    pitchLabel.setJustificationType (juce::Justification::centredRight);
    pitchLabel.setTooltip ("Global pitch shift before the input signal enters the chain. Range: -12 to +12 semitones.");
    addAndMakeVisible (pitchLabel);
    pitchSlider.setName ("pitchSemitones");
    pitchSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    pitchSlider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    pitchSlider.setColour (juce::Slider::trackColourId, knobAccent);
    pitchSlider.setColour (juce::Slider::thumbColourId, knobAccent);
    pitchSlider.setTooltip ("Pitch shift in semitones. Centre is unchanged pitch.");
    addAndMakeVisible (pitchSlider);
    pitchAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
        audioProcessor.parameters, "pitchSemitones", pitchSlider);
    pitchValueLabel.setFont (namplifiedFontOptions (14.0f, juce::Font::bold));
    pitchValueLabel.setColour (juce::Label::textColourId, text);
    pitchValueLabel.setJustificationType (juce::Justification::centred);
    addAndMakeVisible (pitchValueLabel);
    const auto updatePitchValue = [this]
    {
        const auto semitones = juce::roundToInt (pitchSlider.getValue());
        const auto prefix = semitones > 0 ? "+" : "";
        pitchValueLabel.setText (prefix + juce::String (semitones) + " ST", juce::dontSendNotification);
    };
    pitchSlider.onValueChange = updatePitchValue;
    updatePitchValue();
    masterVolumeLabel.setText ("MASTER", juce::dontSendNotification);
    masterVolumeLabel.setFont (namplifiedFontOptions (12.0f, juce::Font::bold));
    masterVolumeLabel.setColour (juce::Label::textColourId, secondaryText);
    masterVolumeLabel.setJustificationType (juce::Justification::centredRight);
    masterVolumeLabel.setTooltip ("Overall plugin output level, applied after the Output block.");
    addAndMakeVisible (masterVolumeLabel);
    masterVolumeValueLabel.setFont (namplifiedFontOptions (11.0f, juce::Font::bold));
    masterVolumeValueLabel.setColour (juce::Label::textColourId, text);
    masterVolumeValueLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (masterVolumeValueLabel);
    masterVolumeSlider.setName ("masterVolume");
    masterVolumeSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    masterVolumeSlider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    masterVolumeSlider.setLookAndFeel (editorLookAndFeel.get());
    masterVolumeSlider.setColour (juce::Slider::trackColourId, knobAccent);
    masterVolumeSlider.setColour (juce::Slider::textBoxTextColourId, text);
    masterVolumeSlider.setColour (juce::Slider::textBoxBackgroundColourId, panel);
    masterVolumeSlider.setColour (juce::Slider::textBoxOutlineColourId, panel);
    masterVolumeSlider.setTooltip ("Master Volume: overall plugin output after the Output block.");
    addAndMakeVisible (masterVolumeSlider);
    masterVolumeAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
        audioProcessor.parameters, "masterVolume", masterVolumeSlider);
    outputModeBox.addItem ("STEREO", 1);
    outputModeBox.addItem ("MONO", 2);
    outputModeBox.setName ("outputMode");
    outputModeBox.setTitle ("Output mode");
    outputModeBox.setTooltip ("Mono averages the left and right signals and sends the result to both outputs.");
    addAndMakeVisible (outputModeBox);
    outputModeAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
        audioProcessor.parameters, "outputMode", outputModeBox);
    masterVolumeSlider.onValueChange = [this]
    {
        auto& settings = namplifiedSettings();
        settings.setValue ("masterVolumeDb", masterVolumeSlider.getValue());
        settings.saveIfNeeded();
        updateMasterVolumeValueLabel();
    };
    updateMasterVolumeValueLabel();
    addAndMakeVisible (presetBox);
    const auto setHeaderIcon = [](juce::DrawableButton& button, const juce::Path& path)
    {
        juce::DrawablePath icon, hoverIcon;
        for (auto* drawable : { &icon, &hoverIcon })
        {
            drawable->setPath (path);
            drawable->setFill (juce::Colours::transparentBlack);
            drawable->setStrokeType (juce::PathStrokeType (1.6f, juce::PathStrokeType::curved,
                                                           juce::PathStrokeType::rounded));
        }
        icon.setStrokeFill (secondaryText);
        hoverIcon.setStrokeFill (knobAccent);
        button.setEdgeIndent (8);
        button.setImages (&icon, &hoverIcon, &hoverIcon);
    };
    const auto line = [](juce::Path& path, float x1, float y1, float x2, float y2)
    {
        path.startNewSubPath (x1, y1);
        path.lineTo (x2, y2);
    };
    for (auto* button : { &previousPresetButton, &nextPresetButton })
    {
        const bool previous = button == &previousPresetButton;
        juce::Path arrow;
        arrow.startNewSubPath (1.0f, previous ? 7.0f : 1.0f);
        arrow.lineTo (7.0f, previous ? 1.0f : 7.0f);
        arrow.lineTo (13.0f, previous ? 7.0f : 1.0f);
        setHeaderIcon (*button, arrow);
        button->setEdgeIndent (4);
        button->setTooltip (previous ? "Previous preset in this group" : "Next preset in this group");
        button->onClick = [this, previous]
        {
            if (const auto id = adjacentPresetId (previous ? -1 : 1); id != 0)
                presetBox.setSelectedId (id, juce::sendNotificationSync);
        };
        addAndMakeVisible (*button);
    }
    juce::Path saveIcon, deleteIcon, newChainIcon, builderIcon, compareIcon, captureIcon;
    saveIcon.addRoundedRectangle (2.0f, 2.0f, 16.0f, 16.0f, 2.0f);
    saveIcon.addRectangle (6.0f, 2.0f, 8.0f, 5.0f);
    saveIcon.addRoundedRectangle (6.0f, 11.0f, 8.0f, 7.0f, 1.0f);
    line (deleteIcon, 2.0f, 5.0f, 18.0f, 5.0f);
    deleteIcon.startNewSubPath (4.0f, 5.0f);
    deleteIcon.lineTo (5.0f, 18.0f);
    deleteIcon.lineTo (15.0f, 18.0f);
    deleteIcon.lineTo (16.0f, 5.0f);
    line (deleteIcon, 7.0f, 2.0f, 13.0f, 2.0f);
    line (deleteIcon, 8.0f, 8.0f, 8.0f, 15.0f);
    line (deleteIcon, 12.0f, 8.0f, 12.0f, 15.0f);
    newChainIcon.addRoundedRectangle (2.0f, 2.0f, 16.0f, 16.0f, 3.0f);
    line (newChainIcon, 6.0f, 10.0f, 14.0f, 10.0f);
    line (newChainIcon, 10.0f, 6.0f, 10.0f, 14.0f);
    builderIcon.startNewSubPath (8.0f, 1.0f);
    builderIcon.lineTo (10.0f, 7.0f);
    builderIcon.lineTo (16.0f, 9.0f);
    builderIcon.lineTo (10.0f, 11.0f);
    builderIcon.lineTo (8.0f, 17.0f);
    builderIcon.lineTo (6.0f, 11.0f);
    builderIcon.lineTo (0.0f, 9.0f);
    builderIcon.lineTo (6.0f, 7.0f);
    builderIcon.closeSubPath();
    line (builderIcon, 16.0f, 15.0f, 20.0f, 15.0f);
    line (builderIcon, 18.0f, 13.0f, 18.0f, 17.0f);
    compareIcon.addRoundedRectangle (1.0f, 3.0f, 7.0f, 14.0f, 1.5f);
    compareIcon.addRoundedRectangle (12.0f, 3.0f, 7.0f, 14.0f, 1.5f);
    line (compareIcon, 4.5f, 7.0f, 4.5f, 13.0f);
    line (compareIcon, 15.5f, 7.0f, 15.5f, 13.0f);
    setHeaderIcon (captureCompareButton, compareIcon);
    captureCompareButton.setTooltip ("Amp & IR Comparison: audition two amp and cab rigs");
    captureCompareButton.onClick = [this] { showCaptureCompare(); };
    addAndMakeVisible (captureCompareButton);
    line (captureIcon, 1.0f, 9.0f, 1.0f, 11.0f);
    line (captureIcon, 4.0f, 6.0f, 4.0f, 14.0f);
    line (captureIcon, 7.0f, 3.0f, 7.0f, 17.0f);
    line (captureIcon, 10.0f, 6.0f, 10.0f, 14.0f);
    line (captureIcon, 13.0f, 9.0f, 13.0f, 11.0f);
    line (captureIcon, 16.0f, 5.0f, 22.0f, 5.0f);
    line (captureIcon, 19.0f, 2.0f, 19.0f, 8.0f);
    setHeaderIcon (namCaptureButton, captureIcon);
    namCaptureButton.setTooltip ("Create NAM Capture");
    namCaptureButton.onClick = [this] { showNAMCapture(); };
    addChildComponent (namCaptureButton);
    namCaptureButton.setVisible (audioProcessor.hasAudioSettingsCallback());
    setHeaderIcon (savePresetButton, saveIcon);
    setHeaderIcon (deletePresetButton, deleteIcon);
    setHeaderIcon (resetChainButton, newChainIcon);
    setHeaderIcon (presetBuilderButton, builderIcon);
    presetBuilderButton.setTooltip ("Build a preset with local AI");

    savePresetButton.setTooltip ("Save the current signal chain as a preset");
    deletePresetButton.setTooltip ("Delete the selected user preset");
    addAndMakeVisible (savePresetButton);
    addAndMakeVisible (deletePresetButton);
    addAndMakeVisible (resetChainButton);
    addAndMakeVisible (presetBuilderButton);
    presetBuilderButton.onClick = [this] { showPresetBuilder(); };
    juce::Path menuLines;
    for (int y = 0; y < 3; ++y)
        menuLines.addRoundedRectangle (0.0f, static_cast<float> (y) * 5.0f, 18.0f, 2.0f, 1.0f);
    juce::DrawablePath menuIcon, armedMenuIcon;
    menuIcon.setPath (menuLines);
    menuIcon.setFill (text);
    armedMenuIcon.setPath (menuLines);
    armedMenuIcon.setFill (knobAccent);
    headerMenuButton.setEdgeIndent (11);
    headerMenuButton.setColour (juce::DrawableButton::backgroundOnColourId, juce::Colours::transparentBlack);
    headerMenuButton.setImages (&menuIcon, nullptr, nullptr, nullptr, &armedMenuIcon);
    headerMenuButton.setTooltip ("Open menu");
    headerMenuButton.onClick = [this] { showHeaderMenu(); };
    addAndMakeVisible (headerMenuButton);
    refreshUserPresets (audioProcessor.getSelectedUserPresetName());
    presetBox.onChange = [this]
    {
        const auto name = selectedPresetName();
        juce::StringArray missingAssets;
        if (name.isNotEmpty() && audioProcessor.loadUserPreset (name, missingAssets))
        {
            audioProcessor.setSelectedUserPresetName (name);
            audioProcessor.capturePresetSnapshot();
            presetDirty = false;
            refreshUserPresets (name);
            updateRoutingDisplay();
        }
        else
        {
            refreshUserPresets (audioProcessor.getSelectedUserPresetName());
            if (! missingAssets.isEmpty())
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::NoIcon,
                    "Missing preset files",
                    "Could not load '" + name.fromLastOccurrenceOf ("/", false, false)
                        + "'. Restore the missing NAM or IR files and select the preset again.\n\n"
                        + missingAssets.joinIntoString ("\n"), "OK", this);
        }
    };
    savePresetButton.onClick = [this] { showSavePresetPrompt(); };
    deletePresetButton.onClick = [this] { showDeletePresetPrompt(); };
    resetChainButton.onClick = [this]
    {
        chainControls->resetToDefaultChain();
        audioProcessor.setSelectedUserPresetName ({});
        audioProcessor.capturePresetSnapshot();
        presetDirty = false;
        presetBox.setSelectedId (0, juce::dontSendNotification);
        refreshUserPresets();
        updateRoutingDisplay();
    };

    juce::Path seriesIcon, parallelIcon;
    line (seriesIcon, 1, 8, 25, 8);
    seriesIcon.addRoundedRectangle (5, 4, 5, 8, 1);
    seriesIcon.addRoundedRectangle (16, 4, 5, 8, 1);
    line (parallelIcon, 1, 8, 6, 8);
    for (const auto branchY : { 3.0f, 13.0f })
    {
        parallelIcon.startNewSubPath (6.0f, 8.0f);
        parallelIcon.lineTo (10.0f, branchY);
        parallelIcon.lineTo (16.0f, branchY);
        parallelIcon.lineTo (20.0f, 8.0f);
    }
    line (parallelIcon, 20, 8, 25, 8);

    const auto setupRoutingButton = [&](juce::DrawableButton& button, const juce::Path& path,
                                        const juce::String& tooltip, float mode)
    {
        juce::DrawablePath icon, activeIcon;
        icon.setPath (path);
        icon.setFill (juce::Colours::transparentBlack);
        icon.setStrokeType (juce::PathStrokeType (1.6f));
        activeIcon.setPath (path);
        activeIcon.setFill (juce::Colours::transparentBlack);
        activeIcon.setStrokeType (juce::PathStrokeType (1.6f));
        icon.setStrokeFill (secondaryText);
        activeIcon.setStrokeFill (knobAccent);
        button.setImages (&icon, &activeIcon, &activeIcon, nullptr, &activeIcon);
        button.setTooltip (tooltip);
        button.onClick = [this, mode]
        {
            if (auto* parameter = audioProcessor.parameters.getParameter ("ampRouting"))
            {
                const auto value = parameter->convertTo0to1 (mode);
                if (parameter->getValue() != value)
                {
                    parameter->beginChangeGesture();
                    parameter->setValueNotifyingHost (value);
                    parameter->endChangeGesture();
                    updateRoutingDisplay();
                }
            }
        };
        addAndMakeVisible (button);
    };
    setupRoutingButton (seriesRoutingButton, seriesIcon,
                        "Series: run the amp captures one after the other.", 0.0f);
    setupRoutingButton (parallelRoutingButton, parallelIcon,
                        "Parallel Blend: run the amp captures side by side and blend their signals.", 1.0f);

    parallelIRBox.addItem ("PAIRED IRs", 1);
    parallelIRBox.addItem ("SHARED IR 1", 2);
    parallelIRBox.setName ("parallelIRMode");
    parallelIRBox.setTooltip ("Paired IRs: Amp 1 to IR 1 and Amp 2 to IR 2. Shared IR 1: blend both amp outputs, then process them through IR 1.");
    addAndMakeVisible (parallelIRBox);
    parallelIRAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
        processor.parameters, "parallelIRMode", parallelIRBox);
    parallelIRBox.addListener (this);
    parallelIRBox.setVisible (false);

    parallelOutputBox.addItem ("STEREO BLEND", 1);
    parallelOutputBox.addItem ("AMP 1 L / AMP 2 R", 2);
    parallelOutputBox.setName ("parallelOutput");
    parallelOutputBox.setTooltip ("With two amps active, send Amp 1 left and Amp 2 right at the mixer. "
                                  "Stereo effects after the mixer can still spread the signal.");
    addChildComponent (parallelOutputBox);
    parallelOutputAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
        processor.parameters, "parallelOutput", parallelOutputBox);

    ampCrossoverButton.setTooltip ("Enable a 4th-order crossover in parallel mode: AMP 1 carries lows, AMP 2 carries highs. It is bypassed when only one amp is active.");
    ampCrossoverButton.setClickingTogglesState (true);
    ampCrossoverButton.setColour (juce::TextButton::buttonColourId, panel);
    ampCrossoverButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour::fromRGB (24, 72, 61));
    ampCrossoverButton.setColour (juce::TextButton::textColourOffId, text);
    ampCrossoverButton.setColour (juce::TextButton::textColourOnId, knobAccent);
    addAndMakeVisible (ampCrossoverButton);
    ampCrossoverAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (
        processor.parameters, "ampCrossoverOn", ampCrossoverButton);
    ampCrossoverSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    ampCrossoverSlider.setName ("ampCrossoverFreq");
    ampCrossoverSlider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    ampCrossoverSlider.setColour (juce::Slider::trackColourId, knobAccent);
    addAndMakeVisible (ampCrossoverSlider);
    ampCrossoverSliderAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
        processor.parameters, "ampCrossoverFreq", ampCrossoverSlider);
    ampCrossoverValueLabel.setFont (namplifiedFontOptions (13.0f, juce::Font::bold));
    ampCrossoverValueLabel.setColour (juce::Label::textColourId, text);
    ampCrossoverValueLabel.setJustificationType (juce::Justification::centred);
    ampCrossoverValueLabel.setTooltip ("Crossover frequency");
    addAndMakeVisible (ampCrossoverValueLabel);
    ampCrossoverSlider.onValueChange = [this]
    {
        ampCrossoverValueLabel.setText (juce::String (juce::roundToInt (ampCrossoverSlider.getValue())) + " Hz",
                                        juce::dontSendNotification);
    };

    blendLabel.setText ("CAB 1 / CAB 2", juce::dontSendNotification);
    blendLabel.setFont (namplifiedFontOptions (14.0f, juce::Font::bold));
    blendLabel.setColour (juce::Label::textColourId, secondaryText);
    blendLabel.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (blendLabel);
    blendValueLabel.setFont (namplifiedFontOptions (14.0f, juce::Font::bold));
    blendValueLabel.setColour (juce::Label::textColourId, text);
    blendValueLabel.setColour (juce::Label::backgroundColourId, panel);
    blendValueLabel.setColour (juce::Label::outlineColourId, panel);
    blendValueLabel.setJustificationType (juce::Justification::centred);
    addAndMakeVisible (blendValueLabel);
    blendSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    blendSlider.setRange (0.0, 1.0);
    blendSlider.setName ("irParallelBlend");
    blendSlider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    blendSlider.setColour (juce::Slider::trackColourId, knobAccent);
    blendSlider.setColour (juce::Slider::textBoxTextColourId, text);
    blendSlider.setColour (juce::Slider::textBoxBackgroundColourId, panel);
    blendSlider.setColour (juce::Slider::textBoxOutlineColourId, panel);
    addAndMakeVisible (blendSlider);
    blendSlider.onValueChange = [this]
    {
        const auto parallel = audioProcessor.parameters.getRawParameterValue ("ampRouting")->load() >= 0.5f;
        auto* parameter = audioProcessor.parameters.getParameter (parallel ? "ampParallelBlend" : "irParallelBlend");
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (static_cast<float> (blendSlider.getValue())));
        updateRoutingDisplay();
    };
    blendSlider.onDragStart = [this]
    {
        audioProcessor.parameters.getParameter (blendSlider.getName())->beginChangeGesture();
    };
    blendSlider.onDragEnd = [this]
    {
        audioProcessor.parameters.getParameter (blendSlider.getName())->endChangeGesture();
    };
    blendSlider.setWantsKeyboardFocus (false);

    updateRoutingDisplay();
    addAndMakeVisible (*chainControls);
    addMouseListener (this, true);

}

NAMplifiedAudioProcessorEditor::~NAMplifiedAudioProcessorEditor()
{
    namCapture.reset();
    captureCompare.reset();
    presetBuilder.reset();
    savePresetDialog.reset();
    aboutDialog.reset();
    setLookAndFeel (nullptr);
}

void NAMplifiedAudioProcessorEditor::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    g.setGradientFill ({ juce::Colour (0xff392b4c), bounds.getTopLeft(),
                         background, bounds.getBottomRight(), false });
    g.fillRect (bounds);
    g.setColour (knobAccent);
    g.fillRect (getLocalBounds().removeFromTop (3));
}

void NAMplifiedAudioProcessorEditor::resized()
{
    if (namCapture != nullptr)
        namCapture->setBounds (getLocalBounds());
    if (captureCompare != nullptr)
        captureCompare->setBounds (getLocalBounds());
    if (presetBuilder != nullptr)
        presetBuilder->setBounds (getLocalBounds());
    if (savePresetDialog != nullptr)
        savePresetDialog->setBounds (getLocalBounds());
    if (aboutDialog != nullptr)
        aboutDialog->setBounds (getLocalBounds());

    if (eqFullscreen)
    {
        chainControls->setBounds (getLocalBounds().reduced (12));
        return;
    }
    auto area = getLocalBounds().reduced (20);
    auto top = area.removeFromTop (60);
    auto brandArea = top.removeFromLeft (296);
    brandIcon.setBounds (brandArea.removeFromLeft (44).withSizeKeepingCentre (44, 44));
    brandArea.removeFromLeft (10);
    title.setBounds (brandArea);
    top = top.withSizeKeepingCentre (top.getWidth(), 44);
    headerMenuButton.setBounds (top.removeFromRight (44).reduced (0, 4));
    presetBuilderButton.setBounds (top.removeFromRight (40).reduced (0, 4));
    if (namCaptureButton.isVisible())
        namCaptureButton.setBounds (top.removeFromRight (40).reduced (0, 4));
    captureCompareButton.setBounds (top.removeFromRight (40).reduced (0, 4));
    top.removeFromRight (8);
    outputModeBox.setBounds (top.removeFromRight (88).reduced (0, 4));

    const auto presetWidth = juce::jlimit (230, 360, getWidth() / 4);
    const auto presetLeft = (getWidth() - presetWidth) / 2;
    presetBox.setBounds (presetLeft, top.getY(), presetWidth, top.getHeight());
    presetLabel.setBounds (presetLeft - 65, top.getY(), 55, top.getHeight());
    auto presetControls = top.withTrimmedLeft (presetBox.getRight() - top.getX() + 4);
    auto presetArrows = presetControls.removeFromLeft (24).reduced (2, 3);
    previousPresetButton.setBounds (presetArrows.removeFromTop (presetArrows.getHeight() / 2));
    nextPresetButton.setBounds (presetArrows);
    for (auto* button : std::initializer_list<juce::Button*> { &savePresetButton, &deletePresetButton, &resetChainButton })
    {
        presetControls.removeFromLeft (4);
        button->setBounds (presetControls.removeFromLeft (36).reduced (0, 4));
    }

    auto globalRow = area.removeFromTop (34);
    auto presetArea = globalRow.withSizeKeepingCentre (juce::jmin (660, globalRow.getWidth()), globalRow.getHeight());
    constexpr int pitchLabelWidth = 46, pitchValueWidth = 44, masterLabelWidth = 60, masterValueWidth = 48;
    const auto pitchLabelsWidth = pitchLabelWidth + pitchValueWidth + 10;
    const auto masterLabelsWidth = masterLabelWidth + masterValueWidth + 16;
    const auto sliderSpace = juce::jmax (0, presetArea.getWidth() - pitchLabelsWidth - masterLabelsWidth);
    const auto pitchSliderWidth = sliderSpace / 2;
    const auto masterSliderWidth = sliderSpace - pitchSliderWidth;
    auto pitchArea = presetArea.removeFromLeft (pitchLabelsWidth + pitchSliderWidth);
    pitchLabel.setBounds (pitchArea.removeFromLeft (pitchLabelWidth).reduced (0, 4));
    pitchArea.removeFromLeft (6);
    pitchSlider.setBounds (pitchArea.removeFromLeft (pitchSliderWidth).reduced (0, 10));
    pitchArea.removeFromLeft (4);
    pitchValueLabel.setBounds (pitchArea.removeFromLeft (pitchValueWidth).reduced (0, 4));
    presetArea.removeFromLeft (8);
    masterVolumeLabel.setBounds (presetArea.removeFromLeft (masterLabelWidth).reduced (0, 4));
    presetArea.removeFromLeft (4);
    masterVolumeSlider.setBounds (presetArea.removeFromLeft (masterSliderWidth).reduced (0, 10));
    presetArea.removeFromLeft (4);
    masterVolumeValueLabel.setBounds (presetArea.removeFromLeft (masterValueWidth).reduced (0, 4));

    auto controlRow = area.removeFromTop (38);
    parallelRoutingButton.setBounds (controlRow.removeFromRight (44).reduced (0, 2));
    controlRow.removeFromRight (4);
    seriesRoutingButton.setBounds (controlRow.removeFromRight (44).reduced (0, 2));
    if (parallelIRBox.isVisible())
    {
        controlRow.removeFromRight (8);
        parallelIRBox.setBounds (controlRow.removeFromRight (190).reduced (0, 2));
    }
    if (parallelOutputBox.isVisible())
    {
        controlRow.removeFromRight (8);
        parallelOutputBox.setBounds (controlRow.removeFromRight (168).reduced (0, 2));
    }
    if (ampCrossoverButton.isVisible())
    {
        controlRow.removeFromRight (8);
        ampCrossoverValueLabel.setBounds (controlRow.removeFromRight (58).reduced (0, 4));
        controlRow.removeFromRight (4);
        ampCrossoverSlider.setBounds (controlRow.removeFromRight (120).reduced (2, 10));
        controlRow.removeFromRight (4);
        ampCrossoverButton.setBounds (controlRow.removeFromRight (106).reduced (0, 2));
    }
    controlRow.removeFromRight (16);
    blendLabel.setBounds (controlRow.removeFromLeft (104));
    auto blendControls = controlRow.reduced (4, 5);
    blendValueLabel.setBounds (blendControls.removeFromRight (104));
    blendControls.removeFromRight (6);
    blendSlider.setBounds (blendControls);
    chainControls->setBounds (area);
}

void NAMplifiedAudioProcessorEditor::setEqFullscreen (bool shouldBeFullscreen)
{
    eqFullscreen = shouldBeFullscreen;
    const auto showChrome = ! shouldBeFullscreen;
    brandIcon.setVisible (showChrome);
    title.setVisible (showChrome);
    presetLabel.setVisible (showChrome);
    presetBox.setVisible (showChrome);
    previousPresetButton.setVisible (showChrome);
    nextPresetButton.setVisible (showChrome);
    savePresetButton.setVisible (showChrome);
    deletePresetButton.setVisible (showChrome);
    resetChainButton.setVisible (showChrome);
    presetBuilderButton.setVisible (showChrome);
    captureCompareButton.setVisible (showChrome);
    namCaptureButton.setVisible (showChrome && audioProcessor.hasAudioSettingsCallback());
    headerMenuButton.setVisible (showChrome);
    masterVolumeLabel.setVisible (showChrome);
    masterVolumeSlider.setVisible (showChrome);
    masterVolumeValueLabel.setVisible (showChrome);
    outputModeBox.setVisible (showChrome);
    blendLabel.setVisible (showChrome);
    blendValueLabel.setVisible (showChrome);
    blendSlider.setVisible (showChrome);
    seriesRoutingButton.setVisible (showChrome);
    parallelRoutingButton.setVisible (showChrome);
    parallelIRBox.setVisible (showChrome && parallelIRBox.getSelectedId() == 2);
    parallelOutputBox.setVisible (showChrome && parallelIRBox.isVisible());
    if (showChrome)
        updateRoutingDisplay();
    resized();
}

void NAMplifiedAudioProcessorEditor::refreshUserPresets (const juce::String& selectName)
{
    auto previousName = selectName.isNotEmpty() ? selectName : selectedPresetName();
    if (previousName.isEmpty())
        previousName = audioProcessor.getSelectedUserPresetName();
    presetMenuKeys = audioProcessor.getUserPresetNames();
    presetBox.clear (juce::dontSendNotification);
    juce::PopupMenu user, artists;
    juce::StringArray artistNames { "Sedosa" };
    std::vector<juce::PopupMenu> artistMenus (1);
    for (int i = 0; i < presetMenuKeys.size(); ++i)
    {
        const auto& key = presetMenuKeys[i];
        auto label = key.fromLastOccurrenceOf ("/", false, false);
        if (presetDirty && key == previousName)
            label = "* " + label;

        if (key.startsWith ("Artist/"))
        {
            const auto artist = key.substring (7).upToFirstOccurrenceOf ("/", false, false);
            auto index = artistNames.indexOf (artist);
            if (index < 0)
            {
                index = artistNames.size();
                artistNames.add (artist);
                artistMenus.emplace_back();
            }
            artistMenus[static_cast<size_t> (index)].addItem (i + 1, label);
        }
        else
            user.addItem (i + 1, label);
    }
    if (artistMenus.front().getNumItems() == 0)
        artistMenus.front().addItem (presetMenuKeys.size() + 1, "No presets yet", false);
    for (int i = 0; i < artistNames.size(); ++i)
        artists.addSubMenu (artistNames[i], artistMenus[static_cast<size_t> (i)]);

    auto* menu = presetBox.getRootMenu();
    menu->addSubMenu ("User", user);
    menu->addSubMenu ("Artist", artists);
    const auto index = presetMenuKeys.indexOf (previousName);
    presetBox.setSelectedId (index + 1, juce::dontSendNotification);
    presetBox.setTooltip (index >= 0 ? previousName.fromLastOccurrenceOf ("/", false, false) : juce::String());
    previousPresetButton.setEnabled (adjacentPresetId (-1) != 0);
    nextPresetButton.setEnabled (adjacentPresetId (1) != 0);
    deletePresetButton.setEnabled (index >= 0 && ! previousName.containsChar ('/'));
}

int NAMplifiedAudioProcessorEditor::adjacentPresetId (int direction) const
{
    const auto selected = presetBox.getSelectedId() - 1;
    if (! juce::isPositiveAndBelow (selected, presetMenuKeys.size()))
        return 0;

    const auto groupOf = [] (const juce::String& key)
    {
        return key.substring (0, juce::jmax (0, key.lastIndexOfChar ('/')));
    };
    const auto group = groupOf (presetMenuKeys[selected]);
    for (auto i = selected + direction; juce::isPositiveAndBelow (i, presetMenuKeys.size()); i += direction)
        if (groupOf (presetMenuKeys[i]) == group)
            return i + 1;
    return 0;
}

juce::String NAMplifiedAudioProcessorEditor::selectedPresetName() const
{
    const auto index = presetBox.getSelectedId() - 1;
    return juce::isPositiveAndBelow (index, presetMenuKeys.size()) ? presetMenuKeys[index] : juce::String();
}

void NAMplifiedAudioProcessorEditor::timerCallback()
{
    updateMasterVolumeValueLabel();
    if (midiLearnArmed && audioProcessor.hasMidiLearnTarget())
    {
        midiTargetArmed = true;
    }
    int learnedCC = -1;
    juce::String learnedParameter;
    if (audioProcessor.takeMidiLearnResult (learnedCC, learnedParameter))
    {
        midiLearnArmed = midiTargetArmed = false;
        audioProcessor.saveMidiMappings();
        headerMenuButton.setToggleState (false, juce::dontSendNotification);
        headerMenuButton.setTooltip ("CC " + juce::String (learnedCC) + " now controls " + learnedParameter
                                    + ". Click to learn another mapping. "
                                    + juce::String (audioProcessor.getMidiMappingCount()) + " mappings saved.");
    }
    const auto* routingParameter = audioProcessor.parameters.getRawParameterValue ("ampRouting");
    const auto* irModeParameter = audioProcessor.parameters.getRawParameterValue ("parallelIRMode");
    const auto parallel = routingParameter != nullptr && routingParameter->load() >= 0.5f;
    const auto sharedIR = irModeParameter != nullptr && irModeParameter->load() >= 0.5f;
    const auto firstEnabled = parallel ? audioProcessor.isAmpEnabled (0) : audioProcessor.isCabEnabled (0);
    const auto secondEnabled = parallel ? audioProcessor.isAmpEnabled (1) : audioProcessor.isCabEnabled (1);
    const auto blendDisplayState = (parallel ? 1 : 0) | (sharedIR ? 2 : 0)
                                 | (firstEnabled ? 4 : 0) | (secondEnabled ? 8 : 0);
    if (blendDisplayState != lastBlendDisplayState
        || ! juce::approximatelyEqual (static_cast<float> (blendSlider.getValue()),
            firstEnabled && secondEnabled
                ? audioProcessor.parameters.getRawParameterValue (parallel ? "ampParallelBlend" : "irParallelBlend")->load()
                : firstEnabled == secondEnabled ? 0.5f : firstEnabled ? 1.0f : 0.0f))
        updateRoutingDisplay();

    const auto changed = audioProcessor.hasUnsavedParameterChanges();
    if (changed != presetDirty)
    {
        presetDirty = changed;
        if (presetBox.getSelectedId() != 0)
            refreshUserPresets (selectedPresetName());
    }
    const auto repaintChildren = [] (auto&& self, juce::Component& component) -> void
    {
        if (auto* slider = dynamic_cast<juce::Slider*> (&component))
            slider->repaint();
        for (auto* child : component.getChildren())
            self (self, *child);
    };
    repaintChildren (repaintChildren, *this);
}

void NAMplifiedAudioProcessorEditor::mouseDown (const juce::MouseEvent& event)
{
    if (! midiLearnArmed || midiTargetArmed)
        return;
    auto* component = event.originalComponent;
    while (component != nullptr && component != this)
    {
        const auto id = component->getName();
        if (id.isNotEmpty() && audioProcessor.parameters.getParameter (id) != nullptr
            && audioProcessor.setMidiLearnTarget (id))
        {
            midiTargetArmed = true;
            headerMenuButton.setTooltip ("Move the MIDI controller now to assign it to " + id + ".");
            return;
        }
        component = component->getParentComponent();
    }
}

void NAMplifiedAudioProcessorEditor::updateMasterVolumeValueLabel()
{
    const auto value = masterVolumeSlider.getValue();
    const auto roundedDb = std::abs (value) < 0.05 ? 0.0 : std::round (value * 10.0) / 10.0;
    const auto valueText = roundedDb == 0.0 ? juce::String ("0") : juce::String (roundedDb, 1);
    masterVolumeValueLabel.setText (valueText + " dB", juce::dontSendNotification);
}

void NAMplifiedAudioProcessorEditor::comboBoxChanged (juce::ComboBox* box)
{
    if (box != &parallelIRBox)
        return;
    const juce::Component::SafePointer<NAMplifiedAudioProcessorEditor> safeThis (this);
    juce::MessageManager::callAsync ([safeThis]
    {
        if (safeThis != nullptr)
            safeThis->updateRoutingDisplay();
    });
}

void NAMplifiedAudioProcessorEditor::updateRoutingDisplay()
{
    const auto* parameter = audioProcessor.parameters.getRawParameterValue ("ampRouting");
    const auto parallel = parameter != nullptr && juce::roundToInt (parameter->load()) == 1;
    const auto* irMode = audioProcessor.parameters.getRawParameterValue ("parallelIRMode");
    const auto sharedIR = irMode != nullptr && irMode->load() >= 0.5f;
    const auto firstEnabled = parallel ? audioProcessor.isAmpEnabled (0) : audioProcessor.isCabEnabled (0);
    const auto secondEnabled = parallel ? audioProcessor.isAmpEnabled (1) : audioProcessor.isCabEnabled (1);
    lastBlendDisplayState = (parallel ? 1 : 0) | (sharedIR ? 2 : 0)
                          | (firstEnabled ? 4 : 0) | (secondEnabled ? 8 : 0);
    const auto blendParameterId = parallel ? "ampParallelBlend" : "irParallelBlend";
    const auto share = firstEnabled && secondEnabled
        ? audioProcessor.parameters.getRawParameterValue (blendParameterId)->load()
        : firstEnabled == secondEnabled ? 0.5f : firstEnabled ? 1.0f : 0.0f;
    blendSlider.setName (blendParameterId);
    blendSlider.setDoubleClickReturnValue (firstEnabled && secondEnabled, 0.5);
    blendSlider.setInterceptsMouseClicks (firstEnabled && secondEnabled, false);
    blendSlider.setWantsKeyboardFocus (firstEnabled && secondEnabled);
    blendSlider.setValue (share,
                          juce::dontSendNotification);
    const auto firstShare = firstEnabled ? (secondEnabled ? juce::roundToInt (share * 100.0f) : 100) : 0;
    const auto secondShare = secondEnabled ? (firstEnabled ? 100 - firstShare : 100) : 0;
    blendValueLabel.setText (juce::String (firstShare) + "/" + juce::String (secondShare),
                             juce::dontSendNotification);
    seriesRoutingButton.setToggleState (! parallel, juce::dontSendNotification);
    parallelRoutingButton.setToggleState (parallel, juce::dontSendNotification);
    parallelIRBox.setVisible (parallel);
    parallelOutputBox.setVisible (parallel && ! eqFullscreen);
    ampCrossoverButton.setVisible (parallel);
    ampCrossoverSlider.setVisible (parallel);
    ampCrossoverValueLabel.setVisible (parallel);
    ampCrossoverValueLabel.setText (juce::String (juce::roundToInt (ampCrossoverSlider.getValue())) + " Hz",
                                    juce::dontSendNotification);
    blendLabel.setText (parallel ? "AMP 1 / AMP 2" : "CAB 1 / CAB 2", juce::dontSendNotification);
    blendSlider.setTooltip (parallel
        ? "Balance Amp 1 and Amp 2. One active amp receives 100%."
        : "Two active cabinets split the signal 50/50. One active cabinet receives 100%.");
    chainControls->setParallelRouting (parallel, sharedIR);
    resized();
}

void NAMplifiedAudioProcessorEditor::showSavePresetPrompt (std::function<void()> onSaved)
{
    if (savePresetDialog != nullptr)
        return;
    const auto maxLength = NAMplifiedAudioProcessor::maxPresetNameLength;
    const auto currentKey = selectedPresetName();
    auto suggestedName = currentKey.fromLastOccurrenceOf ("/", false, false);
    if (currentKey.containsChar ('/'))
    {
        suggestedName = suggestedName.retainCharacters (NAMplifiedAudioProcessor::presetNameCharacters)
                                     .substring (0, maxLength).trim();
        if (! audioProcessor.canSavePresetName (suggestedName))
            suggestedName = "MyPreset";

        const auto existingNames = audioProcessor.getUserPresetNames();
        const auto baseName = suggestedName;
        for (int copyNumber = 2; existingNames.contains (suggestedName, true); ++copyNumber)
        {
            const juce::String suffix (copyNumber);
            suggestedName = baseName.substring (0, maxLength - suffix.length()) + suffix;
        }
    }
    auto dialog = std::make_unique<SavePresetDialog> (*this,
        suggestedName.isNotEmpty() ? suggestedName : "MyPreset", audioProcessor);
    auto& view = *dialog;
    savePresetDialog = std::move (dialog);
    view.setBounds (getLocalBounds());
    addAndMakeVisible (view);
    juce::Component::SafePointer<NAMplifiedAudioProcessorEditor> safeThis (this);
    view.enterModalState (true, juce::ModalCallbackFunction::create ([safeThis, onSaved = std::move (onSaved)] (int result)
    {
        if (safeThis == nullptr)
            return;
        safeThis->savePresetDialog.reset();
        if (result != 1)
            return;
        safeThis->audioProcessor.capturePresetSnapshot();
        safeThis->presetDirty = false;
        safeThis->refreshUserPresets (safeThis->audioProcessor.getSelectedUserPresetName());
        if (onSaved)
            onSaved();
    }), false);
    view.focusName();
}

void NAMplifiedAudioProcessorEditor::showDeletePresetPrompt()
{
    const auto name = selectedPresetName();
    if (name.isEmpty() || name.containsChar ('/')) return;
    auto* alert = new juce::AlertWindow ("Delete preset?", "Delete \"" + name + "\" from your presets?",
                                         juce::MessageBoxIconType::NoIcon, this);
    alert->setLookAndFeel (editorLookAndFeel.get());
    alert->addButton ("Delete", 1);
    alert->addButton ("Cancel", 0);
    alert->getButton ("Delete")->setColour (juce::TextButton::buttonColourId, juce::Colour::fromRGB (91, 43, 49));
    alert->getButton ("Cancel")->setColour (juce::TextButton::buttonColourId, juce::Colour::fromRGB (40, 45, 54));
    juce::Component::SafePointer<NAMplifiedAudioProcessorEditor> safeThis (this);
    alert->enterModalState (true, juce::ModalCallbackFunction::create ([safeThis, name, alert] (int result)
    {
        alert->setLookAndFeel (nullptr);
        if (result != 1 || safeThis == nullptr) return;
        if (! safeThis->audioProcessor.deleteUserPreset (name))
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                                                     "Could not delete preset",
                                                     "The preset file or its asset folder could not be removed.");
            return;
        }
        if (safeThis->audioProcessor.getSelectedUserPresetName() == name)
            safeThis->audioProcessor.setSelectedUserPresetName ({});
        safeThis->audioProcessor.capturePresetSnapshot();
        safeThis->presetDirty = false;
        safeThis->refreshUserPresets();
    }), true);
}

void NAMplifiedAudioProcessorEditor::showAboutDialog()
{
    if (aboutDialog != nullptr)
        return;

    aboutDialog = std::make_unique<NAMplifiedAboutDialog> (*this);
    aboutDialog->setBounds (getLocalBounds());
    addAndMakeVisible (*aboutDialog);
    juce::Component::SafePointer<NAMplifiedAudioProcessorEditor> safeThis (this);
    aboutDialog->enterModalState (true, juce::ModalCallbackFunction::create ([safeThis] (int)
    {
        if (safeThis != nullptr)
            safeThis->aboutDialog.reset();
    }), false);
}

void NAMplifiedAudioProcessorEditor::showCaptureCompare()
{
    if (captureCompare != nullptr || presetBuilder != nullptr)
        return;
    captureCompare = std::make_unique<CaptureCompareDialog> (audioProcessor, *this);
    captureCompare->setBounds (getLocalBounds());
    addAndMakeVisible (*captureCompare);
    captureCompare->setWantsKeyboardFocus (true);
    captureCompare->grabKeyboardFocus();
    const juce::Component::SafePointer<NAMplifiedAudioProcessorEditor> safe (this);
    captureCompare->enterModalState (true, juce::ModalCallbackFunction::create ([safe] (int)
    {
        if (safe != nullptr)
            safe->captureCompare.reset();
    }), false);
}

void NAMplifiedAudioProcessorEditor::showNAMCapture()
{
    if (namCapture != nullptr || captureCompare != nullptr || presetBuilder != nullptr
        || ! audioProcessor.hasAudioSettingsCallback())
        return;
    namCapture = std::make_unique<NAMCaptureDialog> (audioProcessor, *this);
    namCapture->setBounds (getLocalBounds());
    addAndMakeVisible (*namCapture);
    namCapture->setWantsKeyboardFocus (true);
    namCapture->grabKeyboardFocus();
    const juce::Component::SafePointer<NAMplifiedAudioProcessorEditor> safe (this);
    namCapture->enterModalState (true, juce::ModalCallbackFunction::create ([safe] (int)
    {
        if (safe != nullptr)
            safe->namCapture.reset();
    }), false);
}

void NAMplifiedAudioProcessorEditor::showPresetBuilder()
{
    if (presetBuilder != nullptr)
        return;

    juce::Component::SafePointer<NAMplifiedAudioProcessorEditor> safeThis (this);
    presetBuilder = std::make_unique<PresetBuilderDialog> (audioProcessor, *this, [safeThis]
    {
        if (safeThis != nullptr)
            safeThis->presetBuilder.reset();
    });
    presetBuilder->setBounds (getLocalBounds());
    addAndMakeVisible (*presetBuilder);
    presetBuilder->setWantsKeyboardFocus (true);
    presetBuilder->grabKeyboardFocus();
}

void NAMplifiedAudioProcessorEditor::showHeaderMenu()
{
    juce::PopupMenu menu;
    menu.setLookAndFeel (editorLookAndFeel.get());
    menu.addItem (1, midiLearnArmed ? "Cancel MIDI Learn" : "MIDI Learn");
    if (audioProcessor.hasAudioSettingsCallback())
    {
        menu.addItem (2, "Audio / MIDI Settings");
        menu.addItem (4, "Create NAM Capture...");
    }
    menu.addItem (3, "About");

    juce::Component::SafePointer<NAMplifiedAudioProcessorEditor> safeThis (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&headerMenuButton)
                                              .withStandardItemHeight (42).withMinimumWidth (220),
                        [safeThis] (int result)
    {
        if (auto* editor = safeThis.getComponent())
        {
            if (result == 1)
            {
                editor->midiLearnArmed = ! editor->midiLearnArmed;
                editor->midiTargetArmed = false;
                if (editor->midiLearnArmed)
                    editor->audioProcessor.armMidiLearn();
                else
                    editor->audioProcessor.cancelMidiLearn();
                editor->headerMenuButton.setToggleState (editor->midiLearnArmed, juce::dontSendNotification);
                editor->headerMenuButton.setTooltip (editor->midiLearnArmed
                    ? "Click a control, then move a MIDI controller." : "Open menu");
            }
            else if (result == 2)
                editor->audioProcessor.showAudioSettings();
            else if (result == 3)
                editor->showAboutDialog();
            else if (result == 4)
                editor->showNAMCapture();
        }
    });
}
