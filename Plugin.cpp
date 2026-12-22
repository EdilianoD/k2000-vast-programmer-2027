#include <juce_audio_utils/juce_audio_utils.h>
using namespace juce;

struct Proc : AudioProcessor {
    String inId, outId;
    Proc() : AudioProcessor(BusesProperties().withInput("In", AudioChannelSet::stereo()).withOutput("Out", AudioChannelSet::stereo())) {}
    const String getName() const override { return "K2000 Panel"; }
    void prepareToPlay(double, int) override {}
    void releaseResources() override {}
    void processBlock(AudioBuffer<float>&, MidiBuffer&) override {}
    double getTailLengthSeconds() const override { return 0; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool hasEditor() const override { return true; }
    AudioProcessorEditor* createEditor() override;
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const String getProgramName(int) override { return {}; }
    void changeProgramName(int, const String&) override {}
    void getStateInformation(MemoryBlock& m) override { MemoryOutputStream(m, false).writeText(inId + "\n" + outId, false, false, nullptr); }
    void setStateInformation(const void* d, int n) override {
        auto a = StringArray::fromLines(String::fromUTF8((const char*) d, n)); inId = a[0]; outId = a[1]; }
};

struct Editor : AudioProcessorEditor, Timer, MidiInputCallback {
    Proc& p;
    std::unique_ptr<MidiInput> in; std::unique_ptr<MidiOutput> out;
    ComboBox inBox, outBox; Label status; TextButton diag { "Copiar diagnostico" };
    OwnedArray<TextButton> keys;
    Array<MidiDeviceInfo> ins = MidiInput::getAvailableDevices(), outs = MidiOutput::getAvailableDevices();
    CriticalSection lock; std::vector<uint8> text, gfx, rawText;
    int waiting = 0, tx = -1, ty = -1, tries = 0; uint32 sentAt = 0; bool wantGfx = false;
    Rectangle<int> screen { 10, 46, 960, 256 };

    Editor(Proc& pr) : AudioProcessorEditor(pr), p(pr) {
        for (auto* c : std::initializer_list<Component*>{ &inBox, &outBox, &status, &diag }) addAndMakeVisible(c);
        inBox.setTextWhenNothingSelected("Entrada MIDI"); outBox.setTextWhenNothingSelected("Salida MIDI");
        for (int i = 0; i < ins.size(); ++i) inBox.addItem(ins[i].name, i + 1);
        for (int i = 0; i < outs.size(); ++i) outBox.addItem(outs[i].name, i + 1);
        inBox.onChange = [this] { open(); }; outBox.onChange = [this] { open(); };
        for (int i = 0; i < ins.size(); ++i) if (ins[i].identifier == p.inId) inBox.setSelectedId(i + 1, dontSendNotification);
        for (int i = 0; i < outs.size(); ++i) if (outs[i].identifier == p.outId) outBox.setSelectedId(i + 1, dontSendNotification);
        diag.onClick = [this] {
            const ScopedLock l(lock);
            SystemClipboard::copyTextToClipboard("TEXTO " + String((int) rawText.size()) + "\n"
                + String::toHexString(rawText.data(), (int) rawText.size())); };
        const std::pair<const char*, int> b[] = {
            {"A",34},{"B",35},{"C",36},{"D",37},{"E",38},{"F",39},
            {"Program",64},{"Setup",65},{"Q.Access",66},{"Effects",71},{"MIDI",68},{"Master",67},
            {"Song",70},{"Disk",69},{"Edit",32},{"Exit",33},{"Enter",13},{"Cancel",11},
            {"Izq",18},{"Der",19},{"Arriba",16},{"Abajo",17},{"-",23},{"+",22},
            {"1",1},{"2",2},{"3",3},{"4",4},{"5",5},{"Chan -",21},
            {"6",6},{"7",7},{"8",8},{"9",9},{"0",0},{"Chan +",20},
            {"+/-",10},{"Clear",12} };
        int i = 0;
        for (auto& [name, code] : b) {
            auto* k = keys.add(new TextButton(name)); addAndMakeVisible(k);
            k->onClick = [this, c = code] { tx = -1; press(c); };
            k->setBounds(10 + (i % 6) * 160, 310 + (i / 6) * 38 + (i >= 6 ? 6 : 0), 156, 34); ++i;
        }
        inBox.setBounds(10, 10, 280, 28); outBox.setBounds(300, 10, 280, 28);
        status.setBounds(590, 10, 220, 28); diag.setBounds(820, 10, 150, 28);
        setSize(980, 590); open(); startTimer(50);
    }
    ~Editor() override { stopTimer(); in.reset(); }

    void open() {
        in.reset(); out.reset(); waiting = 0;
        int i = inBox.getSelectedId() - 1, o = outBox.getSelectedId() - 1;
        if (i >= 0) { p.inId = ins[i].identifier; in = MidiInput::openDevice(p.inId, this); if (in) in->start(); }
        if (o >= 0) { p.outId = outs[o].identifier; out = MidiOutput::openDevice(p.outId); }
        status.setText(in && out ? "Conectando..." : "Elegi puertos libres", dontSendNotification);
    }
    void send(std::initializer_list<int> body) {
        std::vector<uint8> d { 7, 0, 0x78 };
        for (int v : body) d.push_back((uint8) v);
        if (out) out->sendMessageNow(MidiMessage::createSysExMessage(d.data(), (int) d.size()));
    }
    void press(int c) { send({ 0x14, 9, c, 0, 8, c, 0 }); wantGfx = true; }
    void handleIncomingMidiMessage(MidiInput*, const MidiMessage& m) override {
        const ScopedLock l(lock);
        if (m.isProgramChange()) wantGfx = true;
        if (! m.isSysEx() || m.getSysExDataSize() < 4) return;
        auto* d = m.getSysExData(); int n = m.getSysExDataSize() - 4;
        if (d[0] != 7 || d[2] != 0x78 || d[3] != 0x19) return;
        if (waiting == 0x15 && n <= 1000) { rawText.assign(d + 4, d + 4 + n); if (n >= 320) text = rawText; waiting = 0; wantGfx = true; }
        else if (waiting == 0x18 && n >= 2560) { gfx.assign(d + 4, d + 4 + n); waiting = 0; wantGfx = false; }
    }
    void timerCallback() override {
        const ScopedLock l(lock);
        if (! in || ! out) return;
        if (waiting != 0) {
            if (Time::getMillisecondCounter() - sentAt < 3000) return;
            waiting = 0; status.setText("Sin respuesta", dontSendNotification);
        } else if (! text.empty()) { status.setText("Sincronizado", dontSendNotification); }
        repaint(screen);
        if (tx >= 0 && ! wantGfx) step();
        waiting = wantGfx ? 0x18 : 0x15; wantGfx = false; sentAt = Time::getMillisecondCounter();
        send({ waiting });
    }
    bool pixel(int x, int y) const { return gfx.size() >= 2560 && (gfx[(size_t) (y * 40 + x / 6)] >> (5 - x % 6) & 1); }
    bool lit(int col, int row) const {
        for (int y = row * 8; y < row * 8 + 7; ++y) for (int x = col * 6; x < col * 6 + 6; ++x) if (! pixel(x, y)) return false;
        return true;
    }
    // mueve el cursor (bloque resaltado) hacia la celda clickeada
    void step() {
        if (lit(tx, ty) || --tries < 0) { tx = -1; return; }
        int best = 10000, cx = 0, cy = 0;
        for (int r = 1; r < 7; ++r) for (int c = 0; c < 40; ++c) if (lit(c, r)) {
            int dist = std::abs(c - tx) + 8 * std::abs(r - ty);
            if (dist < best) { best = dist; cx = c; cy = r; } }
        if (best == 10000) { tx = -1; return; }
        press(cy > ty ? 16 : cy < ty ? 17 : cx > tx ? 18 : 19);
    }
    void mouseDown(const MouseEvent& e) override {
        if (! screen.contains(e.getPosition())) return;
        int col = (e.x - screen.getX()) / 24, row = (e.y - screen.getY()) / 32;
        if (row == 7) { tx = -1; press(34 + jmin(5, (e.x - screen.getX()) / 160)); }
        else if (row > 0) { tx = col; ty = row; tries = 12; }
    }
    void mouseWheelMove(const MouseEvent&, const MouseWheelDetails& w) override {
        if (w.deltaY != 0) { send({ 0x14, 0x0D, 0x40, w.deltaY > 0 ? 65 : 63 }); wantGfx = true; }
    }
    void paint(Graphics& g) override {
        g.fillAll(Colour(0xff15171b));
        const Colour bg(0xff0b1a2a), fg(0xffe4f2ff);
        g.setColour(bg); g.fillRect(screen);
        const ScopedLock l(lock);
        g.setColour(fg);
        for (int y = 0; y < 64; ++y) for (int x = 0; x < 240; ++x)
            if (pixel(x, y)) g.fillRect(10 + x * 4, 46 + y * 4, 4, 4);
        g.setFont(FontOptions(Font::getDefaultMonospacedFontName(), 28.0f, Font::bold));
        if (text.size() >= 320) for (int k = 0; k < 320; ++k) {
            int c = text[(size_t) k], col = k % 40, row = k / 40;
            if (c <= 32 || c > 126) continue;
            g.setColour(pixel(col * 6, row * 8) ? bg : fg);
            g.drawText(String::charToString((juce_wchar) c), 10 + col * 24, 46 + row * 32, 24, 32, Justification::centred, false);
        }
    }
};
AudioProcessorEditor* Proc::createEditor() { return new Editor(*this); }
AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Proc(); }
