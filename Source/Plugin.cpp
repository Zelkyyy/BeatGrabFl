#include <juce_audio_utils/juce_audio_utils.h>
#include "BeatAnalysis.h"
#include "BeatGrabFonts.h"
using namespace juce;

static File musicDir() { return File::getSpecialLocation (File::userMusicDirectory).getChildFile ("BeatGrab"); }
static File toolsDir() { return File::getSpecialLocation (File::commonApplicationDataDirectory).getChildFile ("BeatGrab").getChildFile ("tools"); }

static Colour bg, accent, textCol, glass, line, muted;
static void setTheme (Colour b, Colour a, Colour t)
{
    bg = b.withAlpha (1.0f);
    textCol = t.withAlpha (1.0f);
    // Keep an old black or transparent accent from hiding every accent-painted control.
    const auto distance = [] (Colour x, Colour y)
    {
        return std::max ({ std::abs (int (x.getRed()) - int (y.getRed())),
                           std::abs (int (x.getGreen()) - int (y.getGreen())),
                           std::abs (int (x.getBlue()) - int (y.getBlue())) });
    };
    accent = a.withAlpha (1.0f);
    if (a.getAlpha() < 32 || distance (accent, bg) < 24)
    {
        const Colour violet (0xffb18aff);
        accent = distance (violet, bg) >= 48 ? violet : bg.contrasting();
    }
    glass = textCol.withAlpha (0.08f); line = textCol.withAlpha (0.15f); muted = textCol.withAlpha (0.7f);
}

// A tinted vertical fill and a fading rim give the surface depth at any theme colour.
static void drawGlass (Graphics& g, Rectangle<float> bounds, float radius, Colour tint)
{
    auto r = bounds.reduced (0.75f);
    ColourGradient fill (tint.interpolatedWith (Colours::white, 0.075f), r.getX(), r.getY(),
                         tint.interpolatedWith (bg, 0.45f), r.getRight(), r.getBottom(), false);
    g.setGradientFill (fill);
    g.fillRoundedRectangle (r, radius);
    g.setGradientFill (ColourGradient (textCol.withAlpha (0.32f), r.getX(), r.getY(),
                                       textCol.withAlpha (0.07f), r.getRight(), r.getBottom(), false));
    g.drawRoundedRectangle (r, radius, 1.0f);
}

struct MotionButton : TextButton
{
    using TextButton::TextButton;
    float hover = 0, press = 0;

    void advanceMotion (float blend)
    {
        const auto smooth = [blend] (float value, bool active)
        {
            const float target = active ? 1.0f : 0.0f;
            return std::abs (target - value) < 0.006f ? target : value + blend * (target - value);
        };
        float h = smooth (hover, isEnabled() && (isOver() || hasKeyboardFocus (false)));
        float p = smooth (press, isEnabled() && isDown());
        if (h == hover && p == press) return;
        hover = h;
        press = p;
        repaint();
    }
};

struct Look : LookAndFeel_V4
{
    Typeface::Ptr regular = Typeface::createSystemTypefaceFor (beatgrab_fonts::regular, sizeof (beatgrab_fonts::regular));
    Typeface::Ptr bold = Typeface::createSystemTypefaceFor (beatgrab_fonts::bold, sizeof (beatgrab_fonts::bold));
    Look() { apply(); }
    Typeface::Ptr getTypefaceForFont (const Font& font) override
    {
        return font.isBold() ? bold : regular;
    }
    void apply()
    {
        setColour (ComboBox::backgroundColourId, bg);
        setColour (ComboBox::textColourId, textCol);
        setColour (ComboBox::outlineColourId, line);
        setColour (ComboBox::arrowColourId, textCol);
        setColour (PopupMenu::backgroundColourId, bg);
        setColour (PopupMenu::textColourId, textCol);
        setColour (PopupMenu::highlightedBackgroundColourId, accent);
        setColour (PopupMenu::highlightedTextColourId, accent.contrasting());
        setColour (ColourSelector::backgroundColourId, Colours::transparentBlack);
        setColour (TextEditor::backgroundColourId, glass);
        setColour (TextEditor::textColourId, textCol);
        setColour (CaretComponent::caretColourId, accent);
        setColour (Label::textColourId, muted);
        setColour (TextButton::textColourOffId, accent.contrasting());
        setColour (TextButton::textColourOnId, accent.contrasting());
    }
    void fillTextEditorBackground (Graphics& g, int w, int h, TextEditor& t) override
    {
        g.setColour (t.findColour (TextEditor::backgroundColourId));
        g.fillRoundedRectangle (0, 0, (float) w, (float) h, 11);
    }
    void drawTextEditorOutline (Graphics& g, int w, int h, TextEditor& t) override
    {
        g.setColour (t.hasKeyboardFocus (true) ? accent : line);
        g.drawRoundedRectangle (0.5f, 0.5f, w - 1.0f, h - 1.0f, 11, 1);
    }
    void drawButtonBackground (Graphics& g, Button& b, const Colour&, bool over, bool down) override
    {
        const auto* animated = dynamic_cast<const MotionButton*> (&b);
        const float hover = animated ? animated->hover : float (over);
        const float press = animated ? animated->press : float (down);
        const bool primary = b.getButtonText() == "Download MP3";
        const bool nav = b.getButtonText() == "Import" || b.getButtonText() == "Recents" || b.getButtonText() == "Settings";
        if (nav)
        {
            const float opacity = b.getToggleState() ? 1.0f : hover * 0.65f;
            const float width = 12.0f + 6.0f * opacity + 4.0f * hover - 2.0f * press;
            g.setColour (accent.withAlpha (opacity));
            g.fillRoundedRectangle ((b.getWidth()-width)*0.5f, (float)b.getHeight()-3, width, 2, 1);
            return;
        }
        auto tint = primary ? accent : bg.interpolatedWith (textCol, b.getToggleState() ? 0.20f : 0.065f);
        tint = tint.interpolatedWith (primary ? Colours::white : accent, 0.18f * hover);
        tint = tint.interpolatedWith (bg, 0.16f * press);
        if (! b.isEnabled()) tint = tint.interpolatedWith (bg, 0.5f);
        g.setColour (tint);
        g.fillRoundedRectangle (b.getLocalBounds().toFloat().reduced (1.7f * press, 1.1f * press), 11);

    }
};

struct Player
{
    void load (const File& f)
    {
        AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<AudioFormatReader> r (formats.createReaderFor (f));
        if (r == nullptr) return;
        AudioBuffer<float> fresh (2, (int) r->lengthInSamples);
        r->read (&fresh, 0, fresh.getNumSamples(), 0, true, true);
        std::array<float, 128> envelope{};
        const int n = fresh.getNumSamples();
        for (size_t i = 0; i < envelope.size(); ++i)
        {
            int first = (int)((int64)i*n/128), last = (int)((int64)(i+1)*n/128);
            if (last > first) envelope[i] = fresh.getRMSLevel (0, first, last-first);
        }
        float peak = *std::max_element (envelope.begin(), envelope.end());
        if (peak > 0) for (auto& level : envelope) level = std::sqrt (level/peak);
        const SpinLock::ScopedLockType sl (lock);
        waveform = envelope;
        std::swap (audio, fresh);
        rate = r->sampleRate;
        file = f;
    }

    void render (AudioBuffer<float>& out, AudioPlayHead* head, double hostRate)
    {
        const SpinLock::ScopedTryLockType sl (lock);
        if (! sl.isLocked() || head == nullptr || hostRate <= 0) return;
        auto pos = head->getPosition();
        if (! pos || ! pos->getIsPlaying()) return;
        auto start = pos->getTimeInSamples();
        if (! start) return;

        const double step = rate / hostRate;
        for (int i = 0; i < out.getNumSamples(); ++i)
        {
            const double x = (double) (*start + i) * step;
            const int n = (int) x;
            if (x < 0 || n + 1 >= audio.getNumSamples()) continue;
            const float t = (float) (x - n);
            for (int c = 0; c < jmin (2, out.getNumChannels()); ++c)
                out.addSample (c, i, audio.getSample (c, n) * (1 - t) + audio.getSample (c, n + 1) * t);
        }
    }

    std::array<float, 128> waveform{};
    SpinLock lock;
    AudioBuffer<float> audio;
    double rate = 44100;
    File file;
};

struct PlayerHost { Player player; };

struct Panel : Component
{
    void paint (Graphics& g) override
    {
        drawGlass (g, getLocalBounds().toFloat(), 18, bg.interpolatedWith (textCol, 0.04f));
    }
};

static File trackInfoFile (const File& f, const String& extension)
{
    auto identity = f.getFileName() + "|" + String (f.getSize()) + "|" + String (f.getLastModificationTime().toMilliseconds());
    return musicDir().getChildFile (".track-info").getChildFile (String::toHexString (identity.hashCode64()) + extension);
}

struct TrackCard : Component
{
    File audio;
    Image cover;
    String title;
    bool started = false;

    void showTrack (const File& next)
    {
        audio = next;
        cover = {};
        title.clear();
        if (audio.existsAsFile())
        {
            title = trackInfoFile (audio, ".txt").loadFileAsString().trim();
            if (title.isEmpty()) title = audio.getFileNameWithoutExtension();
            cover = ImageFileFormat::loadFrom (trackInfoFile (audio, ".jpg"));
        }
        setMouseCursor (audio == File() ? MouseCursor::NormalCursor : MouseCursor::DraggingHandCursor);
        repaint();
    }

    void mouseEnter (const MouseEvent&) override { repaint(); }
    void mouseExit (const MouseEvent&) override { repaint(); }
    void mouseDown (const MouseEvent&) override { started = false; }
    void mouseDrag (const MouseEvent& e) override
    {
        if (started || e.getDistanceFromDragStart() < 5 || !audio.existsAsFile()) return;
        started = true;
        DragAndDropContainer::performExternalDragDropOfFiles ({ audio.getFullPathName() }, false, this);
    }

    void paint (Graphics& g) override
    {
        auto box = getLocalBounds().toFloat().reduced (0.5f);
        if (audio == File())
        {
            g.setColour (muted);
            g.setFont (Font (FontOptions (15.0f)));
            g.drawText ("Your downloaded track will appear here", getLocalBounds(), Justification::centred);
            return;
        }
        drawGlass (g, box, 13, bg.interpolatedWith (accent, isMouseOver() ? 0.13f : 0.07f));
        Rectangle<float> art (12, 12, 68, 51);
        Path mask;
        mask.addRoundedRectangle (art, 7);
        {
            Graphics::ScopedSaveState save (g);
            g.reduceClipRegion (mask);
            if (cover.isValid())
                g.drawImage (cover, art, RectanglePlacement::fillDestination);
            else
            {
                g.setColour (bg.interpolatedWith (accent, 0.23f));
                g.fillRect (art);
                g.setColour (accent);
                const int heights[] = { 9, 19, 28, 15, 8 };
                for (int i = 0; i < 5; ++i)
                    g.fillRoundedRectangle (30.0f + i*7, 37.5f-heights[i]*0.5f, 4, (float) heights[i], 2);
            }
        }
        g.setColour (muted);
        g.setFont (Font (FontOptions (13.0f)));
        g.drawText ("Ready to import", 93, 10, 271, 17, Justification::centredLeft);
        g.setColour (textCol);
        g.setFont (Font (FontOptions (17.0f, Font::bold)));
        g.drawFittedText (title, 93, 28, 270, 37, Justification::centredLeft, 2);
        g.setColour (accent);
        g.fillRoundedRectangle (378, 18, 168, 39, 10);
        static const Path cursor = Drawable::parseSVGPath ("M 393 28 L 395 46 L 400 41 L 404 48 L 407 46 L 403 39 L 410 38 Z");
        g.setColour (accent.contrasting());
        g.fillPath (cursor);
        g.setFont (Font (FontOptions (15.0f, Font::bold)));
        g.drawText ("Drag to Playlist", 415, 18, 125, 39, Justification::centred);
    }
};

class Editor : public AudioProcessorEditor, private Thread, private Timer, private ListBoxModel, private ChangeListener, public DragAndDropContainer
{
public:
    explicit Editor (AudioProcessor& p) : AudioProcessorEditor (p), Thread ("download"), player (dynamic_cast<PlayerHost&> (p).player)
    {
        loadSettings();
        file = player.file;
        drag.showTrack (file);
        setLookAndFeel (&look);
        url.setTextToShowWhenEmpty ("Paste a YouTube link", muted);
        url.setIndents (14, 0);
        url.setJustification (Justification::centredLeft);
        button.onClick = [this]
        {
            if (isThreadRunning()) return;
            link = url.getText().trim();
            selectedFile = File();
            downloadQuality = quality;
            if (! (link.startsWith ("https://www.youtube.com/") || link.startsWith ("https://youtube.com/")
                   || link.startsWith ("https://youtu.be/")))
                return status.setText ("That isn't a YouTube link", dontSendNotification);
            button.setEnabled (false);
            drag.showTrack (File());
            displayMetrics ("Waiting");
            status.setText ("Downloading...", dontSendNotification);
            startThread();
        };
        status.setJustificationType (Justification::centred);

        for (Component* c : { (Component*) &url, (Component*) &button, (Component*) &status, (Component*) &drag })
            addAndMakeVisible (c);
        list.setModel (this);
        list.setRowHeight (59);
        list.setColour (ListBox::backgroundColourId, Colours::transparentBlack);
        addAndMakeVisible (list);
        refresh();
        list.setVisible (false);

        if (file.existsAsFile()) displayMetrics (cached (file));
        for (auto* b : { &homeBtn, &settingsBtn, &recentBtn })
            addAndMakeVisible (b);
        addChildComponent (settings);
        addChildComponent (colors);

        qualityLabel.setText ("MP3 quality", dontSendNotification);
        qualityBox.addItemList ({ "Best (variable)", "320 kbps", "192 kbps", "128 kbps" }, 1);
        qualityBox.setSelectedId (quality, dontSendNotification);
        qualityBox.onChange = [this] { quality = qualityBox.getSelectedId(); saveSettings(); };
        note.setText ("Higher settings can't add detail that YouTube's audio doesn't have.", dontSendNotification);
        for (Component* c : { (Component*) &qualityLabel, (Component*) &qualityBox, (Component*) &note })
            settings.addAndMakeVisible (c);
        settings.addAndMakeVisible (themeButton);
        themeButton.onClick = [this] { pick (target); showPage (Page::colours); };
        colors.addAndMakeVisible (backBtn);
        backBtn.onClick = [this] { showPage (Page::settings); };

        for (auto* b : { &bgBtn, &accentBtn, &textBtn, &resetBtn })
            colors.addAndMakeVisible (b);
        colors.addAndMakeVisible (picker);
        picker.addChangeListener (this);
        bgBtn.onClick = [this] { pick (0); };
        accentBtn.onClick = [this] { pick (1); };
        textBtn.onClick = [this] { pick (2); };
        resetBtn.onClick = [this] { setTheme (Colour (0xff000000), Colour (0xffb18aff), Colours::white); themeChanged(); pick (target); saveSettings(); };

        homeBtn.onClick = [this] { showPage (Page::home); };
        settingsBtn.onClick = [this] { showPage (Page::settings); };
        recentBtn.onClick = [this] { refresh(); showPage (Page::recent); };
        themeChanged();
        setSize (620, 472);
        showPage (Page::home);
        startTimerHz (30);
    }

    ~Editor() override { stopTimer(); stopThread (5000); setLookAndFeel (nullptr); }

    void paint (Graphics& g) override
    {
        g.fillAll (bg);
        // Keep the centre black; only two soft pools of light reach in from the edges.
        auto light = [&g] (float x, float y, float radius, Colour colour)
        {
            ColourGradient glow (colour, x, y, colour.withAlpha (0.0f), x+radius, y, true);
            glow.addColour (0.55, colour.withMultipliedAlpha (0.34f));
            g.setGradientFill (glow);
            g.fillRect (Rectangle<float> (x-radius, y-radius, 2*radius, 2*radius));
        };
        light (106 + 84*std::sin (phase), -48, 225, accent.withAlpha (0.24f));
        light (512 + 76*std::cos (phase), 482, 205, accent.withRotatedHue (0.065f).withAlpha (0.20f));
        g.setColour (accent);
        // Three nested open contours form a single sound-groove mark.
        for (int i = 0; i < 3; ++i)
        {
            const float dx = 5.0f*i;
            Path groove;
            groove.startNewSubPath (31+dx, 45-dx*0.15f);
            groove.lineTo (38+dx, 30-dx*0.15f);
            groove.quadraticTo (40+dx, 26-dx*0.15f, 44+dx, 26-dx*0.15f);
            g.strokePath (groove, PathStrokeType (2.6f, PathStrokeType::curved, PathStrokeType::rounded));
        }
        g.setColour (textCol);
        g.setFont (Font (FontOptions (look.bold)).withHeight (25));
        g.drawText ("BeatGrab", 65, 16, 160, 40, Justification::centredLeft);
        g.setColour (line);
        g.fillRect (30, 70, 560, 1);
        if (page == Page::settings || page == Page::colours) return;
        g.setColour (textCol);
        g.setFont (Font (FontOptions (look.bold)).withHeight (19));
        g.drawText (page == Page::recent ? "Recent downloads" : "Import audio", 30, 90, 500, 30, Justification::centredLeft);
        if (page == Page::recent)
        {
            if (recent.isEmpty())
            {
                g.setColour (muted);
                g.setFont (Font (FontOptions (look.regular)).withHeight (15));
                g.drawText ("Your downloads will appear here", 30, 178, 560, 40, Justification::centred);
            }
            return;
        }
        g.setColour (bg.interpolatedWith (textCol, 0.045f));
        g.fillRoundedRectangle (30, 194, 560, 139, 16);
        g.setColour (line);
        g.fillRect (299, 216, 1, 66);
        paintMetric (g, 54, "TEMPO  /  BPM", bpmValue);
        paintMetric (g, 325, "MUSICAL KEY", keyValue);
        std::array<float, 128> levels{};
        {
            const SpinLock::ScopedTryLockType sl (player.lock);
            if (sl.isLocked()) levels = player.waveform;
        }
        g.setGradientFill (ColourGradient (accent.withAlpha (0.44f), 54, 314, accent, 566, 314, false));
        for (size_t i = 0; i < levels.size(); ++i)
        {
            float h = jmax (1.2f, 29*levels[i]);
            g.fillRoundedRectangle (54+(float)i*4.0f, 316-h*0.5f, 2.4f, h, 1.2f);
        }
    }

    void resized() override
    {
        homeBtn.setBounds (351, 19, 74, 32);
        recentBtn.setBounds (427, 19, 78, 32);
        settingsBtn.setBounds (508, 19, 82, 32);
        url.setBounds (30, 132, 410, 42);
        button.setBounds (452, 132, 138, 42);
        drag.setBounds (30, 341, 560, 75);
        status.setBounds (30, 424, 560, 29);
        list.setBounds (30, 133, 560, 280);
        settings.setBounds (30, 92, 560, 298);
        colors.setBounds (settings.getBounds());
        qualityLabel.setBounds (18, 22, 185, 34);
        qualityBox.setBounds (224, 22, 254, 34);
        note.setBounds (18, 66, 460, 44);
        themeButton.setBounds (22, 145, 160, 36);
        bgBtn.setBounds (20, 20, 140, 32);
        accentBtn.setBounds (20, 58, 140, 32);
        textBtn.setBounds (20, 96, 140, 32);
        resetBtn.setBounds (20, 147, 140, 30);
        backBtn.setBounds (20, 190, 140, 30);
        picker.setBounds (178, 14, 306, 214);
    }

private:
    float phase = 0;
    double lastTick = 0;
    void timerCallback() override
    {
        const double now = Time::getMillisecondCounterHiRes();
        const float dt = (float) jlimit (0.0, 0.12, (now-lastTick)*0.001);
        lastTick = now;
        if (!isShowing()) return;
        phase = std::fmod (phase + dt * MathConstants<float>::twoPi / 16.0f, MathConstants<float>::twoPi);
        for (auto* control : { &button, &homeBtn, &recentBtn, &settingsBtn, &themeButton, &backBtn,
                               &bgBtn, &accentBtn, &textBtn, &resetBtn })
            if (control->isShowing()) control->advanceMotion (1.0f-std::exp (-dt*15.0f));
        repaint (0, 0, 420, 178);
        repaint (230, 276, getWidth()-230, getHeight()-276);
    }

    static File settingsFile() { return musicDir().getChildFile ("settings.txt"); }

    String bpmValue { "Pending" }, keyValue { "Pending" };

    void paintMetric (Graphics& g, int x, const String& title, const String& value)
    {
        g.setColour (muted);
        g.setFont (Font (FontOptions (look.regular)).withHeight (12));
        g.drawText (title, x, 211, 235, 21, Justification::centredLeft);
        g.setColour (textCol);
        g.setFont (Font (FontOptions (look.regular)).withHeight (46));
        g.drawFittedText (value, x-1, 235, 240, 56, Justification::centredLeft, 1);
    }

    void displayMetrics (const String& details)
    {
        if (details.contains ("  /  "))
        {
            bpmValue = details.upToFirstOccurrenceOf ("  /  ", false, false).replace (" BPM", "");
            keyValue = details.fromFirstOccurrenceOf ("  /  ", false, false);
        }
        else bpmValue = keyValue = details.isEmpty() ? String ("Pending") : details;
        repaint();
    }

    void loadSettings()
    {
        StringArray v;
        v.addLines (settingsFile().loadFileAsString());
        setTheme (Colour (0xff000000), Colour (0xffb18aff), Colours::white);
        if (v.size() < 4) return;
        quality = jlimit (1, 4, v[0].getIntValue());
        if (Colour::fromString (v[1]) == Colour (0xff17171f) && Colour::fromString (v[2]) == Colour (0xff7c5cff)
            && Colour::fromString (v[3]) == Colours::white) return;
        setTheme (Colour::fromString (v[1]), Colour::fromString (v[2]), Colour::fromString (v[3]));
    }

    void saveSettings()
    {
        musicDir().createDirectory();
        settingsFile().replaceWithText (String (quality) + "\n" + bg.toString() + "\n"
                                        + accent.toString() + "\n" + textCol.toString());
    }

    void themeChanged()
    {
        look.apply();
        for (auto* control : { &homeBtn, &settingsBtn, &recentBtn, &themeButton, &bgBtn, &accentBtn, &textBtn, &resetBtn, &backBtn })
        {
            control->setColour (TextButton::textColourOffId, textCol);
            control->setColour (TextButton::textColourOnId, textCol);
        }
        sendLookAndFeelChange();
        url.applyColourToAllText (textCol);
        url.setTextToShowWhenEmpty ("Paste a YouTube link", muted);
        status.setColour (Label::textColourId, muted);
        drag.repaint();
        qualityLabel.setColour (Label::textColourId, textCol);
        note.setColour (Label::textColourId, muted);
        repaint();
    }

    enum class Page { home, recent, settings, colours };
    Page page = Page::home;

    void showPage (Page next)
    {
        page = next;
        for (Component* c : { (Component*) &url, (Component*) &button, (Component*) &drag, (Component*) &status })
            c->setVisible (page == Page::home);
        list.setVisible (page == Page::recent);
        settings.setVisible (page == Page::settings);
        colors.setVisible (page == Page::colours);
        homeBtn.setToggleState (page == Page::home, dontSendNotification);
        recentBtn.setToggleState (page == Page::recent, dontSendNotification);
        settingsBtn.setToggleState (page == Page::settings || page == Page::colours, dontSendNotification);
        repaint();
    }

    void pick (int t)
    {
        target = t;
        bgBtn.setToggleState (t == 0, dontSendNotification);
        accentBtn.setToggleState (t == 1, dontSendNotification);
        textBtn.setToggleState (t == 2, dontSendNotification);
        picker.setCurrentColour (t == 0 ? bg : t == 1 ? accent : textCol, dontSendNotification);
    }

    void changeListenerCallback (ChangeBroadcaster*) override
    {
        auto c = picker.getCurrentColour().withAlpha (1.0f);
        setTheme (target == 0 ? c : bg, target == 1 ? c : accent, target == 2 ? c : textCol);
        themeChanged();
        saveSettings();
    }

    void refresh()
    {
        recent = musicDir().findChildFiles (File::findFiles, false, "*.mp3");
        std::sort (recent.begin(), recent.end(), [] (const File& a, const File& b)
                   { return a.getLastModificationTime() > b.getLastModificationTime(); });
        recentDetails.clear();
        for (const auto& entry : recent) recentDetails.add (cached (entry));
        list.updateContent();
        list.repaint();
    }

    int getNumRows() override { return recent.size(); }

    void paintListBoxItem (int row, Graphics& g, int w, int h, bool selected) override
    {
        if (! isPositiveAndBelow (row, recent.size())) return;
        g.setColour (selected ? line : glass);
        g.fillRoundedRectangle (2.0f, 3.0f, w - 4.0f, h - 6.0f, 14);
        g.setColour (textCol);
        g.setFont (Font (FontOptions (look.regular)).withHeight (13.0f));
        g.drawFittedText (recent[row].getFileNameWithoutExtension(), 12, 6, w - 24, h - 28,
                          Justification::centredLeft, 2);
        g.setColour (muted);
        g.setFont (Font (FontOptions (look.regular)).withHeight (12.0f));
        g.drawText (recentDetails[row].isEmpty() ? "Select to analyse" : recentDetails[row], 12, h-23, w-24, 18, Justification::centredLeft);
    }

    void listBoxItemClicked (int row, const MouseEvent&) override
    {
        if (isThreadRunning() || ! isPositiveAndBelow (row, recent.size())) return;
        selectedFile = recent[row];
        showPage (Page::home);
        button.setEnabled (false);
        drag.showTrack (selectedFile);
        displayMetrics ("Analysing");
        status.setText ("Loading beat...", dontSendNotification);
        startThread();
    }

    static File cacheFile (const File& f)
    {
        auto id = f.getFileName() + "|" + String (f.getSize()) + "|" + String (f.getLastModificationTime().toMilliseconds());
        return musicDir().getChildFile (".analysis-v2").getChildFile (String::toHexString (id.hashCode64()) + ".txt");
    }

    static String cached (const File& f) { return cacheFile (f).loadFileAsString().trim(); }

    String analyseFile (const File& f)
    {
        auto existing = cached (f);
        if (existing.isNotEmpty()) return existing;
        AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<AudioFormatReader> reader (formats.createReaderFor (f));
        if (!reader || reader->sampleRate < 1) return "Analysis unavailable";
        auto length = jmin (reader->lengthInSamples, (int64) (36 * reader->sampleRate));
        std::vector<float> mono;
        // For long files sample three separated passages, avoiding reliance on one intro or break.
        const int parts = reader->lengthInSamples > length ? 3 : 1;
        const int64 partLength = length / parts;
        mono.reserve ((size_t)(length * 11025.0 / reader->sampleRate + 8));
        for (int part = 0; part < parts; ++part)
        {
            int64 start = parts == 1 ? 0 : (reader->lengthInSamples - partLength) * (1 + 4*part) / 10;
            double sum = 0, phase = 0;
            int count = 0;
            AudioBuffer<float> block (2, 8192);
            for (int64 offset = 0; offset < partLength; offset += block.getNumSamples())
            {
                if (threadShouldExit()) return {};
                int n = (int) jmin ((int64) block.getNumSamples(), partLength-offset);
                if (!reader->read (&block, 0, n, start+offset, true, true)) return "Analysis unavailable";
                for (int i = 0; i < n; ++i)
                {
                    sum += reader->numChannels > 1 ? 0.5*(block.getSample (0,i)+block.getSample (1,i)) : block.getSample (0,i);
                    ++count;
                    phase += 11025;
                    while (phase >= reader->sampleRate) { mono.push_back ((float)(sum/count)); phase -= reader->sampleRate; }
                    if (phase < 11025) { sum = 0; count = 0; }
                }
            }
        }
        auto estimate = beatgrab::analyse (mono, [this] { return threadShouldExit(); });
        if (threadShouldExit()) return {};
        static const char* names[] = {"C","C#","D","Eb","E","F","F#","G","Ab","A","Bb","B"};
        String tempo = estimate.bpm ? String (estimate.bpm) + " BPM" : String ("Tempo unclear");
        String key = estimate.key < 0 ? String ("Key unclear") : String (names[estimate.key%12]) + (estimate.key < 12 ? " major" : " minor");
        if (estimate.tentativeTempo) tempo = "~" + tempo;
        if (estimate.tentativeKey) key = "~" + key;
        auto description = tempo + "  /  " + key;
        auto destination = cacheFile (f);
        destination.getParentDirectory().createDirectory();
        destination.replaceWithText (description);
        return description;
    }

    void cacheThumbnail (const File& track, const String& address)
    {
        const auto host = URL (address).getDomain().toLowerCase();
        if (!address.startsWith ("https://") || !(host == "ytimg.com" || host.endsWith (".ytimg.com"))) return;
        auto destination = trackInfoFile (track, ".jpg");
        if (destination.existsAsFile()) return;
        TemporaryFile temporary (destination);
        ChildProcess converter;
        StringArray args { toolsDir().getChildFile ("ffmpeg.exe").getFullPathName(), "-nostdin", "-v", "error",
            "-protocol_whitelist", "https,tls,tcp", "-rw_timeout", "3500000", "-i", address,
            "-frames:v", "1", "-vf", "scale=240:-2", "-c:v", "mjpeg", "-f", "image2", "-y",
            temporary.getFile().getFullPathName() };
        if (!converter.start (args, 0)) return;
        const double deadline = Time::getMillisecondCounterHiRes() + 5000;
        while (converter.isRunning())
        {
            if (threadShouldExit() || Time::getMillisecondCounterHiRes() > deadline) { converter.kill(); return; }
            wait (50);
        }
        if (converter.getExitCode() == 0 && temporary.getFile().getSize() > 0)
            temporary.overwriteTargetFileWithTemporary();
    }

    void run() override
    {
        musicDir().createDirectory();
        File track = selectedFile;
        String artworkUrl;
        if (track == File())
        {
            TemporaryFile temporary, titleOutput, artworkOutput;
            auto result = temporary.getFile();
            StringArray args { toolsDir().getChildFile ("yt-dlp.exe").getFullPathName(),
                "--no-playlist", "-x", "--audio-format", "mp3", "--audio-quality", StringArray ({ "0", "320K", "192K", "128K" })[downloadQuality - 1],
                "--ffmpeg-location", toolsDir().getFullPathName(),
                "--js-runtimes", "deno:" + toolsDir().getChildFile ("deno.exe").getFullPathName(),
                "--windows-filenames", "--no-mtime",
                "-o", musicDir().getChildFile ("%(title)s.%(ext)s").getFullPathName(),
                "--print-to-file", "after_move:filepath", result.getFullPathName(),
                "--print-to-file", "after_move:title", titleOutput.getFile().getFullPathName(),
                "--print-to-file", "after_move:thumbnail", artworkOutput.getFile().getFullPathName(),
                "--", link };

            ChildProcess proc;
            bool ok = proc.start (args, 0); // no output pipes, so it can't stall

            while (ok && proc.isRunning())
            {
                if (threadShouldExit()) { proc.kill(); return; }
                wait (200);
            }

            auto path = result.loadFileAsString().trim();
            if (ok && proc.getExitCode() == 0 && File::isAbsolutePath (path)) {
                track = File (path);
                if (track.existsAsFile())
                {
                    auto nameFile = trackInfoFile (track, ".txt");
                    nameFile.getParentDirectory().createDirectory();
                    nameFile.replaceWithText (titleOutput.getFile().loadFileAsString().trim());
                    artworkUrl = artworkOutput.getFile().loadFileAsString().trim();
                }
            }
        }
        auto path = track.existsAsFile() ? track.getFullPathName() : String();
        String details;
        if (path.isNotEmpty())
        {
            Component::SafePointer<Editor> editor (this);
            MessageManager::callAsync ([editor, track] {
                if (editor != nullptr) {
                    editor->drag.showTrack (track);
                    editor->displayMetrics ("Analysing");
                    editor->status.setText ("Listening for tempo and key...", dontSendNotification);
                }
            });
            player.load (track);
            details = analyseFile (track);
            if (!threadShouldExit()) cacheThumbnail (track, artworkUrl);
        }
        if (threadShouldExit()) return;
        Component::SafePointer<Editor> safe (this);

        MessageManager::callAsync ([safe, path, details]
        {
            if (safe == nullptr) return;
            safe->button.setEnabled (true);
            if (path.isEmpty())
            {
                safe->drag.showTrack (safe->file);
                safe->displayMetrics ({});
                return safe->status.setText ("Failed: check the link and tools folder", dontSendNotification);
            }
            safe->file = File (path);
            safe->displayMetrics (details);
            safe->status.setText (details.contains ("~") ? "~ indicates a tentative estimate" : String(), dontSendNotification);
            safe->refresh();
            safe->repaint();
            safe->drag.showTrack (safe->file);
        });
    }

    Player& player;
    Look look;
    ListBox list;
    Panel settings, colors;
    MotionButton settingsBtn { "Settings" }, homeBtn { "Import" }, backBtn { "Back to settings" }, recentBtn { "Recents" },
               bgBtn { "Background" }, accentBtn { "Accent" }, textBtn { "Text" }, resetBtn { "Reset" };
    ComboBox qualityBox;
    Label qualityLabel, note;
    ColourSelector picker { ColourSelector::showColourspace };
    int quality = 1, target = 0;
    Array<File> recent;
    TextEditor url;
    MotionButton button { "Download MP3" };
    Label status;
    TrackCard drag;
    String link;
    File file, selectedFile;
    int downloadQuality = 1;
    StringArray recentDetails;
    MotionButton themeButton { "Change theme" };
};

class Processor : public AudioProcessor, public PlayerHost
{
public:
    Processor() : AudioProcessor (BusesProperties().withInput ("In", AudioChannelSet::stereo())
                                                   .withOutput ("Out", AudioChannelSet::stereo())) {}
    void prepareToPlay (double, int) override {}
    void releaseResources() override {}
    void processBlock (AudioBuffer<float>& b, MidiBuffer&) override { player.render (b, getPlayHead(), getSampleRate()); }
    AudioProcessorEditor* createEditor() override { return new Editor (*this); }
    bool hasEditor() const override { return true; }
    const String getName() const override { return "BeatGrab"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const String getProgramName (int) override { return {}; }
    void changeProgramName (int, const String&) override {}
    void getStateInformation (MemoryBlock& m) override
    {
        auto path = player.file.getFullPathName();
        m.replaceAll (path.toRawUTF8(), path.getNumBytesAsUTF8());
    }
    void setStateInformation (const void* d, int size) override
    {
        auto path = String::fromUTF8 ((const char*) d, size);
        if (File::isAbsolutePath (path)) player.load (File (path));
    }
};

AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Processor(); }
