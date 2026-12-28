#include <juce_audio_utils/juce_audio_utils.h>
#include "BeatAnalysis.h"
using namespace juce;

static File musicDir() { return File::getSpecialLocation (File::userMusicDirectory).getChildFile ("BeatGrab"); }
static File toolsDir() { return File::getSpecialLocation (File::commonApplicationDataDirectory).getChildFile ("BeatGrab").getChildFile ("tools"); }

static Colour bg, accent, textCol, glass, line, muted;
static void setTheme (Colour b, Colour a, Colour t)
{
    bg = b; accent = a; textCol = t;
    glass = t.withAlpha (0.08f); line = t.withAlpha (0.22f); muted = t.withAlpha (0.7f);
}

struct Look : LookAndFeel_V4
{
    Look() { apply(); }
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
        g.fillRoundedRectangle (0, 0, (float) w, (float) h, 21);
    }
    void drawTextEditorOutline (Graphics& g, int w, int h, TextEditor& t) override
    {
        g.setColour (t.hasKeyboardFocus (true) ? accent : line);
        g.drawRoundedRectangle (0.5f, 0.5f, w - 1.0f, h - 1.0f, 21, 1);
    }
    void drawButtonBackground (Graphics& g, Button& b, const Colour&, bool over, bool down) override
    {
        const bool navigation = b.getButtonText() == "Settings" || b.getButtonText() == "Colors" || b.getButtonText() == "Recents";
        if (navigation)
        {
            g.setColour (over || down ? line : glass);
            g.fillRoundedRectangle (b.getLocalBounds().toFloat(), 9);
            return;
        }
        auto c = ! b.isEnabled() ? line : down ? accent.darker (0.2f) : over ? accent.brighter (0.15f) : accent;
        g.setColour (c);
        g.fillRoundedRectangle (b.getLocalBounds().toFloat(), 21);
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
        const SpinLock::ScopedLockType sl (lock);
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
        g.setColour (bg);
        g.fillAll();
        g.setColour (line);
        g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (1), 16, 1);
    }
};

class Editor : public AudioProcessorEditor, private Thread, private ListBoxModel, private ChangeListener, public DragAndDropContainer
{
public:
    explicit Editor (AudioProcessor& p) : AudioProcessorEditor (p), Thread ("download"), player (dynamic_cast<PlayerHost&> (p).player)
    {
        file = player.file;
        if (file.existsAsFile())
            drag.setText ("Loaded on this track\n" + file.getFileName(), dontSendNotification);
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
            status.setText ("Downloading...", dontSendNotification);
            startThread();
        };
        drag.setJustificationType (Justification::centred);
        drag.setColour (Label::textColourId, textCol);
        drag.addMouseListener (this, false);

        for (Component* c : { (Component*) &url, (Component*) &button, (Component*) &status, (Component*) &drag })
            addAndMakeVisible (c);
        list.setModel (this);
        list.setRowHeight (59);
        list.setColour (ListBox::backgroundColourId, Colours::transparentBlack);
        addAndMakeVisible (list);
        refresh();
        list.setVisible (false);

        loadSettings();
        if (file.existsAsFile()) status.setText (cached (file), dontSendNotification);
        for (auto* b : { &settingsBtn, &colorsBtn, &recentBtn })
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
        themeButton.onClick = [this] { colorsBtn.triggerClick(); };

        for (auto* b : { &bgBtn, &accentBtn, &textBtn, &resetBtn })
            colors.addAndMakeVisible (b);
        colors.addAndMakeVisible (picker);
        picker.addChangeListener (this);
        bgBtn.onClick = [this] { pick (0); };
        accentBtn.onClick = [this] { pick (1); };
        textBtn.onClick = [this] { pick (2); };
        resetBtn.onClick = [this] { setTheme (Colour (0xff17171f), Colour (0xff7c5cff), Colours::white); themeChanged(); pick (target); saveSettings(); };

        settingsBtn.onClick = [this] { toggle (settings, colors); };
        colorsBtn.onClick = [this] { pick (target); toggle (colors, settings); };
        recentBtn.onClick = [this]
        {
            list.setVisible (! list.isVisible());
            setSize (list.isVisible() ? 700 : 480, 300);
            repaint();
        };
        themeChanged();
        setSize (480, 300);
    }

    ~Editor() override { stopThread (5000); setLookAndFeel (nullptr); }

    void paint (Graphics& g) override
    {
        g.fillAll (bg);

        if (list.isVisible())
        {
        g.setColour (glass);
        g.fillRoundedRectangle (472, 12, 216, 276, 22);
        g.setColour (textCol);
        g.setFont (Font (FontOptions (15.0f, Font::bold)));
        g.drawText ("Recent downloads", 488, 20, 190, 24, Justification::centredLeft);
        }
        g.setColour (textCol);
        g.setFont (Font (FontOptions (22.0f, Font::bold)));
        g.setColour (accent);
        g.fillRoundedRectangle (24, 23, 4, 18, 2);
        g.setColour (textCol);
        g.drawText ("BeatGrab", 36, 18, 200, 28, Justification::centredLeft);

        auto box = drag.getBounds().toFloat();
        g.setColour (glass);
        g.fillRoundedRectangle (box, 22);
        g.setColour (file.existsAsFile() ? accent : line);
        g.drawRoundedRectangle (box, 22, 1.0f);
    }

    void resized() override
    {
        list.setBounds (480, 50, 204, 236);
        settingsBtn.setBounds (196, 18, 84, 28);
        colorsBtn.setBounds (288, 18, 76, 28);
        recentBtn.setBounds (372, 18, 84, 28);
        settings.setBounds (24, 60, 432, 222);
        colors.setBounds (24, 60, 432, 222);
        themeButton.setBounds (16, 138, 150, 34);
        qualityLabel.setBounds (16, 20, 120, 30);
        qualityBox.setBounds (140, 20, 200, 30);
        note.setBounds (16, 60, 400, 50);
        bgBtn.setBounds (12, 14, 110, 30);
        accentBtn.setBounds (12, 52, 110, 30);
        textBtn.setBounds (12, 90, 110, 30);
        resetBtn.setBounds (12, 178, 110, 30);
        picker.setBounds (134, 10, 286, 202);
        auto r = getLocalBounds().withWidth (480).reduced (24, 18);
        r.removeFromTop (46);
        url.setBounds (r.removeFromTop (42));
        r.removeFromTop (10);
        button.setBounds (r.removeFromTop (42));
        status.setBounds (r.removeFromTop (30));
        drag.setBounds (r);
    }

    void mouseDrag (const MouseEvent& e) override
    {
        if (e.eventComponent == &drag && file.existsAsFile() && ! isDragAndDropActive())
            performExternalDragDropOfFiles ({ file.getFullPathName() }, false, this);
    }

private:
    static File settingsFile() { return musicDir().getChildFile ("settings.txt"); }

    void loadSettings()
    {
        StringArray v;
        v.addLines (settingsFile().loadFileAsString());
        setTheme (Colour (0xff17171f), Colour (0xff7c5cff), Colours::white);
        if (v.size() < 4) return;
        quality = jlimit (1, 4, v[0].getIntValue());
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
        for (auto* tab : { &settingsBtn, &colorsBtn, &recentBtn })
            tab->setColour (TextButton::textColourOffId, textCol);
        sendLookAndFeelChange();
        url.applyColourToAllText (textCol);
        url.setTextToShowWhenEmpty ("Paste a YouTube link", muted);
        status.setColour (Label::textColourId, muted);
        drag.setColour (Label::textColourId, textCol);
        qualityLabel.setColour (Label::textColourId, textCol);
        note.setColour (Label::textColourId, muted);
        repaint();
    }

    void toggle (Panel& show, Panel& hide)
    {
        hide.setVisible (false);
        show.setVisible (! show.isVisible());
        show.toFront (false);
    }

    void pick (int t)
    {
        target = t;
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
        g.setFont (Font (FontOptions (13.0f)));
        g.drawFittedText (recent[row].getFileNameWithoutExtension(), 12, 6, w - 24, h - 28,
                          Justification::centredLeft, 2);
        g.setColour (muted);
        g.setFont (Font (FontOptions (12.0f)));
        g.drawText (recentDetails[row].isEmpty() ? "Select to analyse" : recentDetails[row], 12, h-23, w-24, 18, Justification::centredLeft);
    }

    void listBoxItemClicked (int row, const MouseEvent&) override
    {
        if (isThreadRunning() || ! isPositiveAndBelow (row, recent.size())) return;
        selectedFile = recent[row];
        button.setEnabled (false);
        status.setText ("Loading beat...", dontSendNotification);
        startThread();
    }

    static File cacheFile (const File& f)
    {
        auto id = f.getFileName() + "|" + String (f.getSize()) + "|" + String (f.getLastModificationTime().toMilliseconds());
        return musicDir().getChildFile (".analysis").getChildFile (String::toHexString (id.hashCode64()) + ".txt");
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
        auto start = (reader->lengthInSamples - length) / 4;
        std::vector<float> mono;
        double sum = 0, phase = 0;
        int count = 0;
        AudioBuffer<float> block (2, 8192);
        for (int64 offset = 0; offset < length; offset += block.getNumSamples())
        {
            if (threadShouldExit()) return {};
            int n = (int) jmin ((int64) block.getNumSamples(), length-offset);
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
        auto estimate = beatgrab::analyse (mono, [this] { return threadShouldExit(); });
        if (threadShouldExit()) return {};
        static const char* names[] = {"C","C#","D","Eb","E","F","F#","G","Ab","A","Bb","B"};
        String tempo = estimate.bpm ? String (estimate.bpm) + " BPM" : String ("Tempo unclear");
        String key = estimate.key < 0 ? String ("Key unclear") : String (names[estimate.key%12]) + (estimate.key < 12 ? " major" : " minor");
        auto description = tempo + "  /  " + key;
        auto destination = cacheFile (f);
        destination.getParentDirectory().createDirectory();
        destination.replaceWithText (description);
        return description;
    }

    void run() override
    {
        musicDir().createDirectory();
        File track = selectedFile;
        if (track == File())
        {
            TemporaryFile temporary;
            auto result = temporary.getFile();
            StringArray args { toolsDir().getChildFile ("yt-dlp.exe").getFullPathName(),
                "--no-playlist", "-x", "--audio-format", "mp3", "--audio-quality", StringArray ({ "0", "320K", "192K", "128K" })[downloadQuality - 1],
                "--ffmpeg-location", toolsDir().getFullPathName(),
                "--js-runtimes", "deno:" + toolsDir().getChildFile ("deno.exe").getFullPathName(),
                "--windows-filenames", "--no-mtime",
                "-o", musicDir().getChildFile ("%(title)s.%(ext)s").getFullPathName(),
                "--print-to-file", "after_move:filepath", result.getFullPathName(),
                "--", link };

            ChildProcess proc;
            bool ok = proc.start (args, 0); // no output pipes, so it can't stall

            while (ok && proc.isRunning())
            {
                if (threadShouldExit()) { proc.kill(); return; }
                wait (200);
            }

            auto path = result.loadFileAsString().trim();
            if (ok && proc.getExitCode() == 0 && File::isAbsolutePath (path)) track = File (path);
        }
        auto path = track.existsAsFile() ? track.getFullPathName() : String();
        String details;
        if (path.isNotEmpty())
        {
            player.load (track);
            details = analyseFile (track);
        }
        if (threadShouldExit()) return;
        Component::SafePointer<Editor> safe (this);

        MessageManager::callAsync ([safe, path, details]
        {
            if (safe == nullptr) return;
            safe->button.setEnabled (true);
            if (path.isEmpty())
                return safe->status.setText ("Failed: check the link and tools folder", dontSendNotification);
            safe->file = File (path);
            safe->status.setText (details, dontSendNotification);
            safe->refresh();
            safe->repaint();
            safe->drag.setText ("Loaded on this track. Press play, or drag\n" + safe->file.getFileName(), dontSendNotification);
        });
    }

    Player& player;
    Look look;
    ListBox list;
    Panel settings, colors;
    TextButton settingsBtn { "Settings" }, colorsBtn { "Colors" }, recentBtn { "Recents" },
               bgBtn { "Background" }, accentBtn { "Accent" }, textBtn { "Text" }, resetBtn { "Reset" };
    ComboBox qualityBox;
    Label qualityLabel, note;
    ColourSelector picker { ColourSelector::showColourspace };
    int quality = 1, target = 0;
    Array<File> recent;
    TextEditor url;
    TextButton button { "Download MP3" };
    Label status, drag { {}, "Your beat will appear here" };
    String link;
    File file, selectedFile;
    int downloadQuality = 1;
    StringArray recentDetails;
    TextButton themeButton { "Change theme" };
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
