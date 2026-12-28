// Suero: sintetizador wavetable didáctico.
// Idea central: una tabla de onda es un ciclo de audio de 256 muestras.
// El oscilador recorre la tabla con una fase que avanza según la nota tocada.
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_dsp/juce_dsp.h>
#include <array>
using namespace juce;

constexpr int kTableSize = 256;   // muestras por ciclo
constexpr int kNumTables = 8;     // formas de onda disponibles

// Parámetros, en el mismo orden que sus IDs.
enum P { POS, DETUNE, UNISON, CUTOFF, RESO, LFO_RATE, LFO_DEPTH, ATK, DEC, SUS, REL, GAIN, NUM };
static const char* paramIds[NUM] = { "pos", "detune", "unison", "cutoff", "reso", "lforate",
                                     "lfodepth", "atk", "dec", "sus", "rel", "gain" };

struct Preset { const char* name; float v[NUM]; };
static const Preset presets[] = {
 {"Cuerdas",       {.30f,.30f,.80f,.60f,.10f,.30f,.20f,.50f,.40f,.80f,.60f,.70f}},
 {"Bajo",          {.15f,.05f,.00f,.25f,.30f,.10f,.00f,.00f,.40f,.60f,.15f,.75f}},
 {"Campana",       {.90f,.40f,.50f,.80f,.10f,.40f,.10f,.00f,.60f,.00f,.50f,.65f}},
 {"Lead cuadrado", {.28f,.20f,.60f,.70f,.35f,.50f,.25f,.05f,.30f,.75f,.25f,.60f}},
 {"Voz",           {.65f,.15f,.40f,.55f,.20f,.30f,.35f,.45f,.50f,.70f,.50f,.65f}},
 {"Barrido",       {.50f,.50f,.90f,.30f,.60f,.15f,.80f,.30f,.60f,.60f,.70f,.60f}} };

// Tablas de onda. Cada tabla se construye sumando armónicos (senos de frecuencia h).
// La amplitud de cada armónico define la forma: sierra = 1/h, cuadrada = solo impares, etc.
struct WaveBank {
    std::array<std::array<float, kTableSize>, kNumTables> t{};

    static const char* tableName(int i) {
        static const char* n[kNumTables] = { "Seno", "Sierra", "Cuadrada", "Triangular", "Pulso", "Vocal", "Campana", "Ruido" };
        return n[jlimit(0, kNumTables - 1, i)];
    }

    static double harmonicAmp(int k, int h, Random& rnd) {
        const double pi = MathConstants<double>::pi;
        switch (k) {
            case 0: return h == 1 ? 1.0 : 0.0;                                   // Seno: solo fundamental
            case 1: return 1.0 / h;                                              // Sierra: todos los armónicos
            case 2: return (h & 1) ? 1.0 / h : 0.0;                              // Cuadrada: solo impares
            case 3: return (h & 1) ? ((((h - 1) / 2) & 1) ? -1.0 : 1.0) / (h * h) : 0.0; // Triangular
            case 4: return 2.0 * std::sin(pi * h * 0.25) / (pi * h);             // Pulso con 25 % de ancho
            case 5: return h <= 4 ? (h == 2 ? 0.6 : 1.0) / h : 0.0;               // Vocal: pocos armónicos
            case 6: return std::exp(-0.35 * h);                                  // Campana: decae rápido
            default: return rnd.nextFloat() / h;                                 // Ruido: amplitudes aleatorias
        }
    }

    WaveBank() {
        Random rnd(7);
        for (int k = 0; k < kNumTables; ++k) {
            std::array<double, 33> amp{};
            for (int h = 1; h <= 32; ++h) amp[h] = harmonicAmp(k, h, rnd);
            for (int i = 0; i < kTableSize; ++i) {
                double s = 0;
                for (int h = 1; h <= 32; ++h)
                    s += amp[h] * std::sin(MathConstants<double>::twoPi * h * i / kTableSize);
                t[k][i] = (float) s;
            }
            float peak = 0;
            for (auto x : t[k]) peak = jmax(peak, std::abs(x));
            if (peak > 0) for (auto& x : t[k]) x /= peak; // normalizar a -1..1
        }
    }

    // Lee la tabla en una posición (0..7) y una fase (0..1). Mezcla linealmente.
    float sample(float pos, float ph) const {
        const float p = jlimit(0.f, kNumTables - 1.0001f, pos);
        const int a = (int) p, b = jmin(a + 1, kNumTables - 1);
        const float f = p - a;
        const float x = ph * kTableSize;
        const int xi = (int) x, i0 = xi & (kTableSize - 1), i1 = (i0 + 1) & (kTableSize - 1);
        const float fr = x - xi;
        const float va = t[a][i0] + (t[a][i1] - t[a][i0]) * fr;
        const float vb = t[b][i0] + (t[b][i1] - t[b][i0]) * fr;
        return va + (vb - va) * f;
    }
};

struct SynthSound : SynthesiserSound {
    bool appliesToNote(int) override { return true; }
    bool appliesToChannel(int) override { return true; }
};

// Una voz = una nota. Genera la onda, la filtra y le aplica la envolvente.
struct Voice : SynthesiserVoice {
    const WaveBank& bank;
    std::atomic<float>* const* P;
    ADSR env;
    dsp::StateVariableTPTFilter<float> filt;
    double phase[3]{}, lfoPhase = 0, freq = 440;
    float vel = 0;

    Voice(const WaveBank& b, std::atomic<float>* const* p) : bank(b), P(p) {}
    float v(int i) const { return P[i]->load(); }

    bool canPlaySound(SynthesiserSound* s) override { return dynamic_cast<SynthSound*>(s) != nullptr; }

    void prepare(double sr, int block) {
        env.setSampleRate(sr);
        filt.prepare({ sr, (uint32) block, 1 });
        filt.setType(dsp::StateVariableTPTFilterType::lowpass);
    }

    void startNote(int note, float velocity, SynthesiserSound*, int) override {
        freq = MidiMessage::getMidiNoteInHertz(note);
        vel = velocity;
        for (auto& ph : phase) ph = 0;
        filt.reset();
        env.setParameters({ 0.002f + v(ATK) * v(ATK) * 4.f, 0.01f + v(DEC) * v(DEC) * 4.f, v(SUS), 0.01f + v(REL) * v(REL) * 6.f });
        env.noteOn();
    }

    void stopNote(float, bool tail) override {
        if (tail) env.noteOff();
        else { env.reset(); clearCurrentNote(); }
    }

    void pitchWheelMoved(int) override {}
    void controllerMoved(int, int) override {}

    void renderNextBlock(AudioBuffer<float>& out, int start, int num) override {
        if (! isVoiceActive()) return;
        const double sr = getSampleRate();
        const int uni = jlimit(1, 3, 1 + (int) std::round(v(UNISON) * 2.f)); // 1, 2 o 3 voces
        const float pos = v(POS) * (kNumTables - 1);
        const float cents = v(DETUNE) * 30.f;                                 // separación del unísono
        const double base = freq / sr;                                        // avance de fase por muestra

        for (int i = 0; i < num; ++i) {
            // El LFO mueve el corte del filtro. Recalculamos cada 32 muestras para ahorrar CPU.
            lfoPhase += (0.2 + 10.0 * v(LFO_RATE)) / sr;
            lfoPhase -= std::floor(lfoPhase);
            if ((i & 31) == 0) {
                const float lfo = (float) std::sin(MathConstants<double>::twoPi * lfoPhase);
                const float c = jlimit(0.f, 1.f, v(CUTOFF) + lfo * v(LFO_DEPTH) * 0.35f);
                filt.setCutoffFrequency(30.f * std::pow(700.f, c));
                filt.setResonance(0.7f + v(RESO) * 6.f);
            }

            float sum = 0;
            for (int u = 0; u < uni; ++u) {
                const double ratio = std::pow(2.0, ((u - (uni - 1) * 0.5) * cents) / 1200.0);
                sum += bank.sample(pos, (float) phase[u]);
                phase[u] += base * ratio;               // avanzar la fase
                phase[u] -= std::floor(phase[u]);       // mantenerla entre 0 y 1
            }
            sum /= uni;

            const float filtered = filt.processSample(0, sum);
            const float amp = env.getNextSample() * vel * 0.5f;
            for (int ch = 0; ch < out.getNumChannels(); ++ch)
                out.addSample(ch, start + i, filtered * amp);

            if (! env.isActive()) { clearCurrentNote(); break; }
        }
    }
};

struct Proc : AudioProcessor {
    WaveBank bank;
    AudioProcessorValueTreeState apvts { *this, nullptr, "LIO", layout() };
    std::atomic<float>* raw[NUM];
    std::atomic<float> level { 0 };
    Synthesiser synth;

    static AudioProcessorValueTreeState::ParameterLayout layout() {
        AudioProcessorValueTreeState::ParameterLayout l;
        for (int i = 0; i < NUM; ++i)
            l.add(std::make_unique<AudioParameterFloat>(ParameterID { paramIds[i], 1 }, paramIds[i],
                NormalisableRange<float>(0.f, 1.f), presets[0].v[i]));
        return l;
    }

    Proc() : AudioProcessor(BusesProperties().withOutput("Out", AudioChannelSet::stereo(), true)) {
        for (int i = 0; i < NUM; ++i) raw[i] = apvts.getRawParameterValue(paramIds[i]);
        synth.addSound(new SynthSound());
        for (int i = 0; i < 12; ++i) synth.addVoice(new Voice(bank, raw));
    }

    void set(int i, float x) { apvts.getParameter(paramIds[i])->setValueNotifyingHost(x); }
    void applyPreset(int n) { for (int i = 0; i < NUM; ++i) set(i, presets[n].v[i]); }

    void prepareToPlay(double sr, int block) override {
        synth.setCurrentPlaybackSampleRate(sr);
        for (int i = 0; i < synth.getNumVoices(); ++i)
            static_cast<Voice*>(synth.getVoice(i))->prepare(sr, block);
    }
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout& l) const override { return l.getMainOutputChannelSet() == AudioChannelSet::stereo(); }

    void processBlock(AudioBuffer<float>& buf, MidiBuffer& midi) override {
        ScopedNoDenormals nd;
        buf.clear();
        synth.renderNextBlock(buf, midi, 0, buf.getNumSamples());
        buf.applyGain(raw[GAIN]->load() * 1.5f);
        for (int ch = 0; ch < buf.getNumChannels(); ++ch) {
            float* d = buf.getWritePointer(ch);
            for (int i = 0; i < buf.getNumSamples(); ++i) d[i] = std::tanh(d[i]); // límite suave
        }
        level = buf.getMagnitude(0, buf.getNumSamples());
    }

    AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const String getName() const override { return "Suero"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 4; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const String getProgramName(int) override { return "Default"; }
    void changeProgramName(int, const String&) override {}

    void getStateInformation(MemoryBlock& m) override { if (auto x = apvts.copyState().createXml()) copyXmlToBinary(*x, m); }
    void restore(const XmlElement& x) { if (x.hasTagName("LIO")) apvts.replaceState(ValueTree::fromXml(x)); }
    void setStateInformation(const void* d, int s) override { if (auto x = getXmlFromBinary(d, s)) restore(*x); }
};

// Colores propios: grafito, lima y turquesa.
static const Colour graphite(0xff1b1f24), panel(0xff252b33), lime(0xffb8f25c), teal(0xff3fc1c9), text(0xffe6ebf0);

struct Look : LookAndFeel_V4 {
    Look() {
        setColour(ComboBox::backgroundColourId, panel); setColour(ComboBox::textColourId, text);
        setColour(PopupMenu::backgroundColourId, panel); setColour(PopupMenu::textColourId, text);
        setColour(TextButton::buttonColourId, panel); setColour(TextButton::textColourOffId, text);
        setColour(Slider::thumbColourId, lime); setColour(Slider::trackColourId, teal);
        setColour(Label::textColourId, text);
    }
    void drawRotarySlider(Graphics& g, int x, int y, int w, int h, float pos, float a0, float a1, Slider&) override {
        auto area = Rectangle<float>((float) x, (float) y, (float) w, (float) h).reduced(6.f);
        const auto c = area.getCentre();
        const float r = jmin(area.getWidth(), area.getHeight()) * 0.5f;
        const float a = a0 + pos * (a1 - a0);
        g.setColour(graphite); g.fillEllipse(c.x - r, c.y - r, r * 2, r * 2);
        Path track; track.addCentredArc(c.x, c.y, r, r, 0, a0, a1, true);
        g.setColour(panel.brighter(0.2f)); g.strokePath(track, PathStrokeType(3.f));
        Path val; val.addCentredArc(c.x, c.y, r, r, 0, a0, a, true);
        g.setColour(lime); g.strokePath(val, PathStrokeType(3.f));
        g.setColour(text);
        g.drawLine(c.x, c.y, c.x + std::sin(a) * r * 0.8f, c.y - std::cos(a) * r * 0.8f, 2.f);
    }
};

struct Editor : AudioProcessorEditor, private Timer {
    Proc& proc;
    Look look;
    Slider knobs[7], bars[5];
    Label labels[NUM];
    ComboBox preset;
    TextButton save { "Guardar" }, open { "Abrir" };
    std::vector<std::unique_ptr<AudioProcessorValueTreeState::SliderAttachment>> att;
    std::unique_ptr<FileChooser> fc;

    Editor(Proc& pr) : AudioProcessorEditor(pr), proc(pr) {
        setLookAndFeel(&look);
        setSize(760, 470);
        static const char* labelText[NUM] = { "Posicion", "Detune", "Unisono", "Filtro", "Resonancia", "LFO vel.", "LFO prof.",
                                              "Ataque", "Caida", "Sostenido", "Liberacion", "Volumen" };
        for (int i = 0; i < NUM; ++i) {
            Slider& s = i < 7 ? knobs[i] : bars[i - 7];
            if (i < 7) {
                s.setSliderStyle(Slider::RotaryHorizontalVerticalDrag);
                s.setTextBoxStyle(Slider::TextBoxBelow, false, 70, 16);
            } else {
                s.setSliderStyle(Slider::LinearHorizontal);
                s.setTextBoxStyle(Slider::NoTextBox, true, 0, 0);
            }
            addAndMakeVisible(s);
            labels[i].setText(labelText[i], dontSendNotification);
            labels[i].setJustificationType(Justification::centred);
            addAndMakeVisible(labels[i]);
            att.push_back(std::make_unique<AudioProcessorValueTreeState::SliderAttachment>(proc.apvts, paramIds[i], s));
        }

        for (int i = 0; i < (int) std::size(presets); ++i) preset.addItem(presets[i].name, i + 1);
        preset.setTextWhenNothingSelected("Presets");
        preset.onChange = [this] { if (preset.getSelectedId() > 0) proc.applyPreset(preset.getSelectedId() - 1); };
        addAndMakeVisible(preset);

        save.onClick = [this] {
            fc = std::make_unique<FileChooser>("Guardar preset", File(), "*.suero");
            fc->launchAsync(FileBrowserComponent::canSelectFiles | FileBrowserComponent::saveMode, [this](const FileChooser& c) {
                if (c.getResult() != File())
                    if (auto x = proc.apvts.copyState().createXml()) x->writeTo(c.getResult().withFileExtension("suero"));
            });
        };
        open.onClick = [this] {
            fc = std::make_unique<FileChooser>("Abrir preset", File(), "*.suero");
            fc->launchAsync(FileBrowserComponent::canSelectFiles | FileBrowserComponent::openMode, [this](const FileChooser& c) {
                if (c.getResult() != File())
                    if (auto x = parseXML(c.getResult())) proc.restore(*x);
            });
        };
        addAndMakeVisible(save); addAndMakeVisible(open);
        startTimerHz(30);
    }
    ~Editor() override { setLookAndFeel(nullptr); }

    void timerCallback() override { repaint(); }

    void paint(Graphics& g) override {
        g.fillAll(graphite);
        g.setColour(text); g.setFont(Font(FontOptions(26.f, Font::bold)));
        g.drawText("Suero", 16, 10, 260, 34, Justification::left);

        // Visor: dibuja un ciclo de la tabla actual, según la posición.
        const Rectangle<float> area(16.f, 56.f, 728.f, 226.f);
        g.setColour(panel); g.fillRoundedRectangle(area, 8.f);
        const float pos = proc.raw[POS]->load() * (kNumTables - 1);
        Path p;
        for (int i = 0; i <= kTableSize; ++i) {
            const float ph = i / (float) kTableSize;
            const float x = area.getX() + ph * area.getWidth();
            const float y = area.getCentreY() - proc.bank.sample(pos, ph) * area.getHeight() * 0.42f;
            if (i == 0) p.startNewSubPath(x, y); else p.lineTo(x, y);
        }
        g.setColour(lime); g.strokePath(p, PathStrokeType(2.f));
        g.setColour(text.withAlpha(0.7f)); g.setFont(Font(FontOptions(14.f)));
        g.drawText(String("Tabla: ") + WaveBank::tableName(roundToInt(pos)), 26, 62, 300, 20, Justification::left);
    }

    void resized() override {
        preset.setBounds(440, 14, 150, 28); open.setBounds(600, 14, 70, 28); save.setBounds(676, 14, 70, 28);
        for (int i = 0; i < 7; ++i) {
            const int x = 16 + i * 104;
            labels[i].setBounds(x, 296, 100, 18);
            knobs[i].setBounds(x, 316, 100, 100);
        }
        for (int i = 0; i < 5; ++i) {
            const int x = 16 + i * 148;
            labels[7 + i].setBounds(x, 428, 140, 18);
            bars[i].setBounds(x, 446, 140, 22);
        }
    }
};

AudioProcessorEditor* Proc::createEditor() { return new Editor(*this); }
AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Proc(); }
