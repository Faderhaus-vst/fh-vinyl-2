#pragma once

#include "PbPresets.h"

namespace vinyl
{
    //==============================================================================
    /** Preset-Leiste im Kopf, wie bis Kit-Stand 7369480: Symbolpfeile (AluIconButton 26 px), Mulde 24 px mit
        Kategorie und Name 12 px Medium, schlichtes Popup-Menü. Das Kit zeichnet seine PresetBar seit 7369480 nach
        Alu-v2-Schema §6.9 (erhabene Pfeiltasten, Feld 26 px); das eigene Vinyl-2-Design soll sich dadurch nicht
        ändern, deshalb hier (wie in FH Vinyl) die bisherige Fassung (Entscheidung des Nutzers, 27.11.2026). Logik über pb::PresetManager. */
    class ClassicPresetBar : public juce::Component,
                             public juce::SettableTooltipClient,
                             private juce::Timer,
                             private pb::i18n::Listener
    {
    public:
        explicit ClassicPresetBar (pb::PresetManager&);
        ~ClassicPresetBar() override;

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseEnter (const juce::MouseEvent&) override   { repaint(); }
        void mouseExit (const juce::MouseEvent&) override    { repaint(); }

        static constexpr int arrowSize = 26, gap = 4, wellH = 24;

        void showMenu();

    private:
        void timerCallback() override;
        void languageChanged() override   { pb::applyLanguage (*this); }
        void saveAs();
        juce::Rectangle<float> wellBounds() const;

        pb::PresetManager& manager;
        ds::AluIconButton prev { {}, ds::Icon::chevronLeft }, next { {}, ds::Icon::chevronRight };
        juce::String shownText;
        bool shownModified = false;
        std::unique_ptr<juce::AlertWindow> dialog;
        juce::Component::SafePointer<ClassicPresetBar> self { this };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ClassicPresetBar)
    };
}
