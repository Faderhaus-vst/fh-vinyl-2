#include "ClassicPresetBar.h"
#include "PbI18n.h"

using namespace juce;

// Übernommen aus kit/PbPresets.cpp (Kit-Stand vor 7369480), siehe ClassicPresetBar.h
namespace vinyl
{
    using pb::tr;

    namespace
    {
        const char* const userCategory = "Eigene";   // Schlüssel wie im Kit, Anzeige über tr()
        constexpr int saveId = 100000, saveAsId = 100001, deleteId = 100002, folderId = 100003;

        /** Ja/Nein-Rückfrage im Alu-Look (asynchron). */
        void confirm (Component* parent, const String& title, const String& message, const String& yes,
                      std::function<void()> onYes)
        {
            auto options = MessageBoxOptions().withIconType (MessageBoxIconType::QuestionIcon)
                                              .withTitle (title).withMessage (message)
                                              .withButton (yes, 1).withButton (tr ("kit.cancel"), 0)
                                              .withAssociatedComponent (parent);
            AlertWindow::showAsync (options, [onYes = std::move (onYes)] (int result)
            {
                if (result == 1 && onYes)
                    onYes();
            });
        }
    }

    ClassicPresetBar::ClassicPresetBar (pb::PresetManager& m) : manager (m)
    {
        pb::setTooltipKey (prev, "preset.prev.tip");
        pb::setTooltipKey (next, "preset.next.tip");
        prev.onClick = [this] { manager.step (-1); };
        next.onClick = [this] { manager.step (+1); };
        for (auto* b : { &prev, &next })
        {
            b->setWantsKeyboardFocus (true);
            b->setMouseClickGrabsKeyboardFocus (false);
            addAndMakeVisible (*b);
        }
        pb::setTooltipKey (*this, "preset.bar.tip");
        setMouseCursor (MouseCursor::PointingHandCursor);
        startTimerHz (8);
    }

    ClassicPresetBar::~ClassicPresetBar()
    {
        stopTimer();
        if (dialog != nullptr)
            dialog->exitModalState (0);
    }

    Rectangle<float> ClassicPresetBar::wellBounds() const
    {
        auto b = getLocalBounds().toFloat();
        b.removeFromLeft ((float) (arrowSize + gap));
        b.removeFromRight ((float) (arrowSize + gap));
        return b.withSizeKeepingCentre (b.getWidth(), (float) wellH);
    }

    void ClassicPresetBar::resized()
    {
        const int y = (getHeight() - arrowSize) / 2;
        prev.setBounds (0, y, arrowSize, arrowSize);
        next.setBounds (getWidth() - arrowSize, y, arrowSize, arrowSize);
    }

    void ClassicPresetBar::timerCallback()
    {
        const auto text = manager.getCurrentDisplayName();
        const bool modified = manager.isModified();
        if (text != shownText || modified != shownModified)
        {
            shownText = text;
            shownModified = modified;
            repaint();
        }
    }

    void ClassicPresetBar::paint (Graphics& g)
    {
        auto* alu = dynamic_cast<ds::AluLookAndFeel*> (&getLookAndFeel());
        const auto& t = alu != nullptr ? alu->theme() : ds::AluTheme::get (false);
        const auto pc = alu != nullptr ? alu->getPluginColour() : ds::AluTheme::aluIndigo();

        const auto well = wellBounds();
        ds::alu::drawWell (g, well, (float) ds::aluMetrics::readoutRadius, t);

        const bool hover = isMouseOver (false) && well.contains (getMouseXYRelative().toFloat());
        auto text = well.reduced (8.0f, 0.0f);

        // Pfeil nach unten: Klick öffnet die Liste
        const auto chevron = text.removeFromRight (14.0f).withSizeKeepingCentre (14.0f, 14.0f);
        ds::drawIcon (g, ds::Icon::chevronDown, chevron, hover ? t.readout : t.scale);
        text.removeFromRight (4.0f);

        // Kategorie klein davor in pc (die Mulde ist in beiden Modi dunkel), Name in Anzeigefarbe
        const auto category = tr (manager.getCurrentCategory());
        if (category.isNotEmpty() && well.getWidth() >= 150.0f)
        {
            const auto catFont = ds::alu::font (10.0f, ds::Weight::semiBold, false, 0.06f);
            g.setFont (catFont);
            const auto cat = ds::alu::upper (category);
            const float cw = jmin (well.getWidth() * 0.4f, GlyphArrangement::getStringWidth (Font (catFont), cat) + 2.0f);
            g.setColour (pc);
            g.drawText (cat, text.removeFromLeft (cw), Justification::centredLeft, true);
            text.removeFromLeft (6.0f);
        }

        g.setFont (ds::alu::font (12.0f, ds::Weight::medium, false));
        g.setColour (hover ? t.readout.brighter (0.25f) : t.readout);
        auto name = shownText.isNotEmpty() ? shownText : manager.getCurrentDisplayName();
        if (shownModified)
            name << " *";
        g.drawFittedText (name, text.toNearestInt(), Justification::centredLeft, 1, 0.85f);
    }

    void ClassicPresetBar::mouseDown (const MouseEvent& e)
    {
        if (wellBounds().contains (e.position))
            showMenu();
    }

    void ClassicPresetBar::showMenu()
    {
        const auto entries = manager.getEntries();
        PopupMenu menu, userMenu;
        std::vector<std::pair<String, PopupMenu>> categories;

        const auto isCurrent = [this] (const pb::PresetManager::Entry& e)
        {
            if (manager.currentIsUser())
                return e.file == manager.getCurrentFile();
            return ! e.isUser() && e.name == manager.getCurrentName() && e.category == manager.getCurrentCategory();
        };

        for (size_t i = 0; i < entries.size(); ++i)
        {
            const auto& e = entries[i];
            const int id = (int) i + 1;
            if (e.isDefault())
                menu.addItem (id, pb::PresetManager::displayName (e), true, isCurrent (e));
            else if (e.isUser())
                userMenu.addItem (id, e.name, true, isCurrent (e));
            else
            {
                auto it = std::find_if (categories.begin(), categories.end(), [&] (auto& c) { return c.first == e.category; });
                if (it == categories.end())
                {
                    categories.push_back ({ e.category, {} });
                    it = std::prev (categories.end());
                }
                it->second.addItem (id, pb::PresetManager::displayName (e), true, isCurrent (e));
            }
        }

        // Kategorien als Untermenüs; ohne Kategorie direkt in die Liste
        for (auto& [name, sub] : categories)
        {
            if (name.isEmpty())
            {
                PopupMenu::MenuItemIterator it (sub);
                while (it.next())
                    menu.addItem (it.getItem());
            }
            else
            {
                const bool containsCurrent = ! manager.currentIsUser() && manager.getCurrentCategory() == name;
                menu.addSubMenu (tr (name), sub, true, nullptr, containsCurrent);
            }
        }
        if (userMenu.getNumItems() > 0)
            menu.addSubMenu (tr (userCategory), userMenu, true, nullptr, manager.currentIsUser());

        menu.addSeparator();
        if (manager.currentIsUser())
            menu.addItem (saveId, tr ("preset.save"), manager.isModified());
        menu.addItem (saveAsId, tr ("preset.saveAs"));
        if (manager.currentIsUser())
            menu.addItem (deleteId, tr ("preset.delete"));
        menu.addItem (folderId, tr ("preset.openFolder"));

        menu.showMenuAsync (PopupMenu::Options().withTargetComponent (this).withMinimumWidth (getWidth())
                                .withStandardItemHeight (ds::aluMetrics::menuRowH),
                            [safe = self, entries] (int result)
        {
            auto* bar = safe.getComponent();
            if (bar == nullptr || result == 0)
                return;
            auto& m = bar->manager;
            if (result == saveId)
                m.saveUser (m.getCurrentName());
            else if (result == saveAsId)
                bar->saveAs();
            else if (result == deleteId)
            {
                const auto file = m.getCurrentFile();
                confirm (bar, tr ("preset.delete.title"),
                         tr ("preset.delete.question", file.getFileNameWithoutExtension()),
                         tr ("kit.delete"), [safe, file]
                         {
                             if (safe != nullptr)
                                 safe->manager.deleteUser (file);
                         });
            }
            else if (result == folderId)
            {
                auto folder = m.getUserFolder();
                folder.createDirectory();
                folder.startAsProcess();
            }
            else if (isPositiveAndBelow (result - 1, (int) entries.size()))
                m.load (entries[(size_t) (result - 1)]);
        });
    }

    void ClassicPresetBar::saveAs()
    {
        dialog = std::make_unique<AlertWindow> (tr ("preset.save.title"), tr ("preset.save.name"),
                                                MessageBoxIconType::NoIcon, this);
        dialog->setLookAndFeel (&getLookAndFeel());
        const auto suggestion = manager.currentIsUser() ? manager.getCurrentName()
                                                        : (manager.getCurrentName() == "Standard" ? String() : manager.getCurrentDisplayName());
        dialog->addTextEditor ("name", suggestion);
        dialog->addButton (tr ("preset.save"), 1, KeyPress (KeyPress::returnKey));
        dialog->addButton (tr ("kit.cancel"), 0, KeyPress (KeyPress::escapeKey));
        if (auto* editor = dialog->getTextEditor ("name"))
            ds::styleTextEditor (*editor);

        dialog->enterModalState (true, ModalCallbackFunction::create ([safe = self] (int result)
        {
            auto* bar = safe.getComponent();
            if (bar == nullptr || bar->dialog == nullptr)
                return;
            const auto name = bar->dialog->getTextEditorContents ("name").trim();
            bar->dialog->setLookAndFeel (nullptr);
            bar->dialog.reset();
            if (result == 0 || name.isEmpty())
                return;

            const auto file = bar->manager.getUserFolder().getChildFile (File::createLegalFileName (name) + ".pbpreset");
            if (file.existsAsFile() && file != bar->manager.getCurrentFile())
            {
                confirm (bar, tr ("preset.replace.title"), tr ("preset.replace.question", name),
                         tr ("kit.replace"), [safe, name]
                         {
                             if (safe != nullptr)
                                 safe->manager.saveUser (name);
                         });
            }
            else
                bar->manager.saveUser (name);
        }), false);
    }
}
