// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
//
// Host tests for chains: the chain record (core/chain), series, parallel and split
// blocks (BlockEffect) and ChainEffect, with stand-in effects instead of the
// real DSP. tests/host/stubs stands in for libDaisy. Build and run on a PC
// from the repository root, for example with MSVC:
//   cl /std:c++20 /EHsc /I. /Itests\host\stubs <includes> tests\host\chaintests.cpp core\chain\chain.cpp effects\blockeffect.cpp effects\chaineffect.cpp effects\metronome.cpp effects\effect.cpp effects\compoundeffect.cpp core\describe\description.cpp parameters\effectparameter.cpp parameters\enumparameter.cpp parameters\integerparameter.cpp parameters\timeparameter.cpp parameters\valueparameter.cpp sounds.cpp core\config\config.cpp core\link\cobs.cpp core\link\crc16.cpp core\link\link.cpp core\link\log.cpp daisysp.lib /Fe:chaintests.exe && chaintests.exe

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include "controls.h"
#include "core/chain/chain.h"
#include "core/describe/description.h"
#include "effects/blockeffect.h"
#include "effects/chaineffect.h"
#include "effects/metronome.h"
#include "parameters/enumparameter.h"
#include "parameters/timeparameter.h"
#include "parameters/valueparameter.h"
#include "sounds.h"

using namespace perspective;
using namespace perspective::chain;

int perspective::CurrentMetronomeMode() { return 0; }

namespace {

int g_failures = 0;
int g_checks   = 0;

#define CHECK(cond)                                                          \
    do {                                                                     \
        g_checks++;                                                          \
        if (!(cond)) {                                                       \
            g_failures++;                                                    \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
        }                                                                    \
    } while (0)

bool Near(float a, float b) { return std::fabs(a - b) < 1e-5f; }

// ---- Stand-in effects --------------------------------------------------------

// out = in x level (wet only) or in + in x level, so blocks' mixing shows in
// the output. ID 0 level (0-2), ID 3 a three-option enum, ID 5 a time in ms.
class Gain : public Effect {
public:
    Gain() : Effect("gain", "Gain") {}
    void Init(float sampleRate) override {
        sampleRate_ = sampleRate;
        AddParameter(0, new ValueParameter("Level", 0.0f, 2.0f, 1.0f));
        AddParameter(3, new EnumParameter("Shape", {"A", "B", "C"}, 0));
        AddParameter(5, new TimeParameter("Time", 10.0f, 2000.0f, 500.0f));
        AddParameter(6, new ValueParameter("Tempo", 30.0f, 300.0f, 120.0f));
    }
    void Process(const float* in, float* out, size_t size) override {
        float level = GetParameter(0)->GetValue();
        for (size_t i = 0; i < size; i++) out[i] = wetOnly_ ? in[i] * level : in[i] + in[i] * level;
    }
    void Update() override { updates++; }
    void SetTempo(float tempoHz) override { tempo_ = tempoHz; tapped++; }
    float GetEnvelopeBrightness() const override { return envelope; }
    int updates = 0;
    int tapped = 0;
    float envelope = 0.0f;
};

Effect* Create(const char* key) {
    if (std::strcmp(key, "gain") == 0) return new Gain();
    return nullptr;
}

// ---- Building specs ----------------------------------------------------------

Node MakeNode(NodeKind kind, uint8_t parent, const char* key = "") {
    Node n;
    n.kind = kind;
    n.parent = parent;
    std::snprintf(n.key, sizeof(n.key), "%s", key);
    return n;
}

Control ValueControl(uint8_t id, const char* name, float min, float max, float def) {
    Control c;
    c.id = id;
    c.kind = 0;
    c.min = min;
    c.max = max;
    c.def = def;
    std::snprintf(c.name, sizeof(c.name), "%s", name);
    return c;
}

Control EnumControl(uint8_t id, const char* name, std::initializer_list<const char*> options, int def) {
    Control c;
    c.id = id;
    c.kind = 1;
    c.optionCount = static_cast<uint8_t>(options.size());
    c.min = 0.0f;
    c.max = static_cast<float>(options.size() - 1);
    c.def = static_cast<float>(def);
    c.flags = kControlWrap;
    std::snprintf(c.name, sizeof(c.name), "%s", name);
    size_t i = 0;
    for (const char* o : options) std::snprintf(c.options[i++].display, kOptionLen, "%s", o);
    return c;
}

Mapping Map(uint8_t control, uint8_t node, uint8_t id, float scale = 1.0f, float offset = 0.0f) {
    Mapping m;
    m.control = control;
    m.node = node;
    m.id = id;
    m.scale = scale;
    m.offset = offset;
    return m;
}

// series[ gain(1), parallel(2)[ gain(3), gain(4) ] ]
Spec Sample() {
    Spec s;
    std::snprintf(s.key, sizeof(s.key), "sample");
    std::snprintf(s.name, sizeof(s.name), "Sample");
    s.schemaVersion = 3;
    s.nodes = {MakeNode(NodeKind::Series, kNone), MakeNode(NodeKind::Effect, 0, "gain"),
               MakeNode(NodeKind::Parallel, 0), MakeNode(NodeKind::Effect, 2, "gain"),
               MakeNode(NodeKind::Effect, 2, "gain")};
    s.fixed = {{3, 0, 0.5f}, {4, 0, 0.25f}};

    Control mix = ValueControl(0, "K1 Mix", 0.0f, 1.0f, 0.5f);
    mix.binding = 1;
    mix.control = 0;
    mix.macroRole = 1;
    mix.flags = kControlPrimary | kControlScaled;
    mix.scale = 100.0f;
    s.controls = {mix, EnumControl(1, "Mode", {"Time", "Tempo"}, 0)};
    Control time = ValueControl(2, "Time", 10.0f, 2000.0f, 500.0f);
    time.kind = 2;
    time.step = 1.0f;                 // On no knob: E2 steps it when editing
    time.modeToggle = 1;
    time.tempoLink = 3;
    std::snprintf(time.altName, sizeof(time.altName), "Tempo");
    s.controls.push_back(time);
    Control tempo = ValueControl(3, "Tempo BPM", 30.0f, 300.0f, 120.0f);
    tempo.displayRow = kRowHidden;
    s.controls.push_back(tempo);
    s.tempoControl = 3;
    s.envelopeNode = 3;

    s.mappings = {Map(0, 1, 0, 2.0f),          // Mix -> gain 1 level, x2
                  Map(3, 1, 6),                // Tempo -> gain 1's tempo
                  Map(2, 3, 5, 0.5f)};         // Time -> gain 3's time, halved
    Mapping cond = Map(1, 4, 3);               // Mode -> gain 4's shape...
    cond.condControl = 1;
    cond.condOption = 1;                       // ...only in tempo mode
    s.mappings.push_back(cond);
    Mapping recip = Map(2, 4, 6, 60000.0f);    // Time (ms) -> gain 4's tempo in BPM
    recip.kind = MappingKind::Reciprocal;
    s.mappings.push_back(recip);
    return s;
}

std::vector<uint8_t> EncodeSpec(const Spec& s) {
    std::vector<uint8_t> buf(4096);
    size_t len = Encode(s, buf.data(), buf.size());
    buf.resize(len);
    return buf;
}

// ---- Record ------------------------------------------------------------------

void TestRecordRoundTrip() {
    Spec s = Sample();
    CHECK(Validate(s) == Error::None);
    std::vector<uint8_t> rec = EncodeSpec(s);
    CHECK(!rec.empty());
    Spec back;
    CHECK(Decode(rec.data(), rec.size(), back) == Error::None);
    CHECK(std::strcmp(back.key, "sample") == 0 && std::strcmp(back.name, "Sample") == 0);
    CHECK(back.schemaVersion == 3 && back.tempoControl == 3 && back.envelopeNode == 3);
    CHECK(back.nodes.size() == 5 && back.nodes[2].kind == NodeKind::Parallel && back.nodes[4].parent == 2);
    CHECK(std::strcmp(back.nodes[3].key, "gain") == 0);
    CHECK(back.fixed.size() == 2 && back.fixed[1].node == 4 && back.fixed[1].value == 0.25f);
    CHECK(back.controls.size() == 4);
    const Control* mix = back.FindControl(0);
    CHECK(mix && mix->binding == 1 && mix->macroRole == 1 && mix->scale == 100.0f &&
          mix->flags == (kControlPrimary | kControlScaled));
    const Control* mode = back.FindControl(1);
    CHECK(mode && mode->optionCount == 2 && std::strcmp(mode->options[1].display, "Tempo") == 0);
    const Control* time = back.FindControl(2);
    CHECK(time && time->modeToggle == 1 && time->tempoLink == 3 && std::strcmp(time->altName, "Tempo") == 0);
    CHECK(time->binding == 0 && time->control == kNone && time->step == 1.0f && time->flags == 0);
    CHECK(back.mappings.size() == 5 && back.mappings[3].condControl == 1 && back.mappings[3].condOption == 1);
    CHECK(back.mappings[4].kind == MappingKind::Reciprocal && back.mappings[4].scale == 60000.0f);
    // Encoding again gives the same bytes
    CHECK(EncodeSpec(back) == rec);
    // Too small a buffer
    uint8_t small[16];
    CHECK(Encode(s, small, sizeof(small)) == 0);
}

void TestRecordErrors() {
    std::vector<uint8_t> rec = EncodeSpec(Sample());
    Spec out;
    // Every truncation fails, and so does a trailing byte
    bool allFail = true;
    for (size_t len = 0; len < rec.size(); len++) {
        allFail = allFail && Decode(rec.data(), len, out) != Error::None;
    }
    CHECK(allFail);
    std::vector<uint8_t> longer = rec;
    longer.push_back(0);
    CHECK(Decode(longer.data(), longer.size(), out) == Error::Truncated);
    std::vector<uint8_t> bad = rec;
    bad[0] = kFormat + 1;  // A later format
    CHECK(Decode(bad.data(), bad.size(), out) == Error::BadFormat);
    bad[0] = 0;
    CHECK(Decode(bad.data(), bad.size(), out) == Error::BadFormat);

    // A later version's extra control fields are skipped
    {
        Spec s = Sample();
        s.controls.resize(1);
        s.mappings = {Map(0, 1, 0)};
        s.tempoControl = kNone;
        std::vector<uint8_t> r = EncodeSpec(s);
        // The first control's length follows the control count, which is
        // where the same record with no controls ends its mapping count
        Spec bare = s;
        bare.controls.clear();
        bare.mappings.clear();
        size_t at = EncodeSpec(bare).size() - 1;
        uint16_t length = static_cast<uint16_t>(r[at] | (r[at + 1] << 8));
        std::vector<uint8_t> grown(r.begin(), r.begin() + static_cast<long>(at + 2 + length));
        grown.push_back(0xAB);  // A new field
        grown.insert(grown.end(), r.begin() + static_cast<long>(at + 2 + length), r.end());
        grown[at] = static_cast<uint8_t>(length + 1);
        Spec back;
        CHECK(Decode(grown.data(), grown.size(), back) == Error::None && back.controls[0].id == 0);
    }

    auto invalid = [](void (*change)(Spec&)) {
        Spec s = Sample();
        change(s);
        return Validate(s);
    };
    CHECK(invalid([](Spec& s) { s.key[0] = 'S'; }) == Error::BadString);
    CHECK(invalid([](Spec& s) { s.nodes[0].kind = NodeKind::Effect; }) == Error::BadTree);
    CHECK(invalid([](Spec& s) { s.nodes[3].parent = 1; }) == Error::BadTree);          // Parent is an effect
    CHECK(invalid([](Spec& s) { s.nodes[1].parent = 2; }) == Error::BadTree);          // Not pre-order
    CHECK(invalid([](Spec& s) { s.nodes.resize(3); s.fixed.clear(); s.mappings.resize(2); s.envelopeNode = kNone; })
          == Error::BadTree);                                                           // Empty block
    CHECK(invalid([](Spec& s) { std::snprintf(s.nodes[2].key, kKeyLen, "gain"); }) == Error::BadString);
    CHECK(invalid([](Spec& s) { s.fixed[0].node = 9; }) == Error::BadReference);
    CHECK(invalid([](Spec& s) { s.fixed[0].value = NAN; }) == Error::BadControl);
    CHECK(invalid([](Spec& s) { s.controls[1].id = 0; }) == Error::BadControl);       // Duplicate ID
    CHECK(invalid([](Spec& s) { s.controls[0].id = 128; }) == Error::BadControl);     // Block parameter range
    CHECK(invalid([](Spec& s) { s.controls[0].def = 1.5f; }) == Error::BadControl);
    CHECK(invalid([](Spec& s) { s.controls[1].max = 3.0f; }) == Error::BadControl);   // Enum range vs options
    CHECK(invalid([](Spec& s) { s.controls[0].binding = 0; }) == Error::BadControl);  // Control without binding
    // Protocol version 13: on a knob the panel has, or on none
    CHECK(invalid([](Spec& s) { s.controls[0].binding = 2; }) == Error::BadControl);  // Encoder
    CHECK(invalid([](Spec& s) { s.controls[0].binding = 3; }) == Error::BadControl);  // Button
    CHECK(invalid([](Spec& s) { s.controls[0].binding = 4; }) == Error::BadControl);  // Expression pedal: effects only
    // Rows above the status line only (protocol version 13), or auto or hidden
    // Below the row limit, which the display scrolls through (protocol version 17)
    CHECK(invalid([](Spec& s) { s.controls[0].displayRow = NUM_PARAMETER_ROWS; }) == Error::BadControl);
    CHECK(invalid([](Spec& s) { s.controls[0].displayRow = NUM_DISPLAY_ROWS; }) == Error::None);
    CHECK(invalid([](Spec& s) { s.controls[0].displayRow = NUM_PARAMETER_ROWS - 1; }) == Error::None);
    CHECK(invalid([](Spec& s) { s.controls[0].displayRow = 253; }) == Error::BadControl);
    CHECK(invalid([](Spec& s) { s.controls[0].displayRow = NUM_DISPLAY_ROWS - 1; }) == Error::None);
    CHECK(invalid([](Spec& s) { s.controls[0].displayRow = kRowAuto; }) == Error::None);
    CHECK(invalid([](Spec& s) { s.controls[0].displayRow = kRowHidden; }) == Error::None);
    CHECK(invalid([](Spec& s) { s.controls[2].binding = 2; s.controls[2].control = 0; }) == Error::BadControl);
    CHECK(invalid([](Spec& s) { s.controls[0].control = NUM_PANEL_KNOBS; }) == Error::BadControl);  // No K7
    CHECK(invalid([](Spec& s) { s.controls[0].control = kNone; }) == Error::BadControl);
    CHECK(invalid([](Spec& s) { s.controls[0].control = NUM_PANEL_KNOBS - 1; }) == Error::None);  // K6
    CHECK(invalid([](Spec& s) { s.controls[3].binding = 1; s.controls[3].control = 0; }) == Error::None);  // Shares K1
    CHECK(invalid([](Spec& s) { s.controls[2].modeToggle = 0; }) == Error::BadReference);  // Not an enum
    CHECK(invalid([](Spec& s) { s.controls[0].altName[0] = 'X'; }) == Error::BadControl);
    CHECK(invalid([](Spec& s) { s.mappings[0].control = 9; }) == Error::BadReference);
    CHECK(invalid([](Spec& s) { s.mappings[3].condOption = 2; }) == Error::BadReference);
    CHECK(invalid([](Spec& s) { s.tempoControl = 1; }) == Error::BadReference);       // Tempo must be a value
    CHECK(invalid([](Spec& s) { s.pulseNode = 5; }) == Error::BadReference);

    // Depth limit: a straight line of series blocks
    Spec deep = Sample();
    deep.nodes = {MakeNode(NodeKind::Series, kNone)};
    for (uint8_t i = 1; i <= kMaxDepth; i++) deep.nodes.push_back(MakeNode(NodeKind::Series, static_cast<uint8_t>(i - 1)));
    deep.nodes.push_back(MakeNode(NodeKind::Effect, static_cast<uint8_t>(kMaxDepth), "gain"));
    deep.fixed.clear();
    deep.mappings.clear();
    deep.envelopeNode = kNone;
    CHECK(Validate(deep) == Error::BadTree);
    deep.nodes.erase(deep.nodes.begin() + 1);
    for (size_t i = 1; i < deep.nodes.size(); i++) deep.nodes[i].parent = static_cast<uint8_t>(i - 1);
    CHECK(Validate(deep) == Error::None);
}

// ---- ChainEffect -------------------------------------------------------------

void Run(Effect* e, float in, float& out) {
    float x = in;
    e->Process(&x, &out, 1);
}

void TestChainBuild() {
    ChainEffect chain(Sample(), Create);
    chain.Init(48000.0f);
    CHECK(chain.IsValid());
    CHECK(std::strcmp(chain.GetTypeKey(), "sample") == 0 && std::strcmp(chain.GetName(), "Sample") == 0);
    CHECK(chain.GetSchemaVersion() == 3);
    CHECK(chain.GetRoutingMode() == RoutingMode::SERIES && chain.GetChildCount() == 2);

    // Node numbers are the description's pre-order numbers
    for (uint8_t node = 0; node < 5; node++) {
        Effect* e = chain.GetNode(node);
        CHECK(e != nullptr);
        if (node == 0) continue;
        EffectParameter* first = e->GetParameterCount() ? e->GetParameter(0) : nullptr;
        if (first && !first->IsInternal()) CHECK(describe::FindParameter(&chain, node, first->GetId()) == first);
    }
    CHECK(std::strcmp(chain.GetNode(2)->GetTypeKey(), "parallel") == 0);
    CHECK(chain.GetNode(2)->GetRoutingMode() == RoutingMode::PARALLEL);

    // Block parameters are internal: not in the description or values, and
    // the app cannot find them to set
    CHECK(describe::FindParameter(&chain, 2, BlockEffect::kDryLevelId) == nullptr);
    {
        std::vector<uint8_t> desc(8192), values(4096);
        desc.resize(describe::WriteDescription(&chain, 0, 0, desc.data(), desc.size()));
        values.resize(describe::WriteValues(&chain, 0, 0, values.data(), values.size()));
        // Header: effect u8, total u16, start u16, count u8. Records: 5
        // nodes, 4 controls, and 4 parameters on each of the 3 gains; none
        // of the parallel block's 5
        CHECK(desc.size() > 6 && (desc[1] | (desc[2] << 8)) == 5 + 4 + 3 * 4 && desc[5] == 5 + 4 + 3 * 4);
        CHECK(values.size() > 6 && (values[1] | (values[2] << 8)) == 4 + 3 * 4 && values[5] == 4 + 3 * 4);
    }

    // Controls became parameters, with their settings
    EffectParameter* mix = chain.FindParameterById(0);
    CHECK(mix && mix->GetControlBinding() == ControlBinding::POTENTIOMETER && mix->GetIndex() == 0);
    CHECK(mix->GetMacroRole() == MacroRole::MIX && mix->IsMacroPrimary());
    CHECK(mix->GetDisplayType() == DisplayType::SCALED);
    CHECK(chain.FindParameterById(3)->GetDisplayIndex() == -1);
    CHECK(chain.FindParameterById(2)->GetKind() == ParameterKind::TIME);
    // E2's step and direction apply with no binding
    EffectParameter* timeParam = chain.FindParameterById(2);
    CHECK(timeParam->GetControlBinding() == ControlBinding::NONE && timeParam->GetIndex() == -1);
    CHECK(timeParam->GetStepSize() == 1.0f && !timeParam->IsReversed());
    {
        // Auto rows go past the rows shown at a time (protocol version 17),
        // and run out at the row limit: the rest are hidden
        Spec many = Sample();
        for (uint8_t id = 10; id < 16; id++) many.controls.push_back(ValueControl(id, "More", 0.0f, 1.0f, 0.5f));
        Control last = ValueControl(16, "Last", 0.0f, 1.0f, 0.5f);
        last.displayRow = NUM_PARAMETER_ROWS - 1;
        many.controls.push_back(last);
        many.controls.push_back(ValueControl(17, "None left", 0.0f, 1.0f, 0.5f));
        ChainEffect m(many, Create);
        m.Init(48000.0f);
        CHECK(m.IsValid());
        CHECK(m.FindParameterById(15)->GetDisplayIndex() == NUM_DISPLAY_ROWS);  // Rows 0-2, then 3-8
        CHECK(m.FindParameterById(16)->GetDisplayIndex() == NUM_PARAMETER_ROWS - 1);
        CHECK(m.FindParameterById(17)->GetDisplayIndex() == -1);
    }
    {
        Spec reversed = Sample();
        reversed.controls[2].flags = kControlReversed;
        ChainEffect r(reversed, Create);
        r.Init(48000.0f);
        CHECK(r.IsValid() && r.FindParameterById(2)->IsReversed());
    }

    // Fixed values and mappings
    Effect* g1 = chain.GetNode(1);
    Effect* g3 = chain.GetNode(3);
    Effect* g4 = chain.GetNode(4);
    CHECK(Near(g3->FindParameterById(0)->GetValue(), 0.5f));
    CHECK(Near(g4->FindParameterById(0)->GetValue(), 0.25f));
    CHECK(Near(g1->FindParameterById(0)->GetValue(), 1.0f));      // 0.5 x 2
    CHECK(Near(g3->FindParameterById(5)->GetValue(), 250.0f));    // 500 / 2
    CHECK(Near(g4->FindParameterById(6)->GetValue(), 120.0f));    // 60000 / 500

    mix->SetValue(0.75f);
    chain.Update();
    CHECK(Near(g1->FindParameterById(0)->GetValue(), 1.5f));
    mix->SetValue(1.0f);
    chain.Update();
    CHECK(Near(g1->FindParameterById(0)->GetValue(), 2.0f));      // Clamped at the target's max

    // Condition: Mode -> shape only in tempo mode
    EffectParameter* mode = chain.FindParameterById(1);
    CHECK(Near(g4->FindParameterById(3)->GetValue(), 0.0f));
    mode->SetValue(1.0f);
    chain.Update();
    CHECK(Near(g4->FindParameterById(3)->GetValue(), 1.0f));
    mode->SetValue(0.0f);
    chain.Update();
    CHECK(Near(g4->FindParameterById(3)->GetValue(), 1.0f));      // Left as it was

    // Update reaches the whole tree
    int before = static_cast<Gain*>(g4)->updates;
    chain.Update();
    CHECK(static_cast<Gain*>(g4)->updates == before + 1);

    // Audio: series [ g1, parallel(dry + g3 + g4) ]
    // g1 level 2: x -> 3x; parallel: 3x + (3x + 3x*0.5) + (3x + 3x*0.25)
    float out = 0.0f;
    Run(&chain, 1.0f, out);
    CHECK(Near(out, 3.0f + 4.5f + 3.75f));

    // Block parameters on the parallel node: dry off, branch 1 gain 0.5,
    // branch 0 wet only
    Effect* par = chain.GetNode(2);
    par->FindParameterById(BlockEffect::kDryLevelId)->SetValue(0.0f);
    par->FindParameterById(BlockEffect::kBranchGainId + 1)->SetValue(0.5f);
    par->FindParameterById(BlockEffect::kBranchWetOnlyId + 0)->SetValue(1.0f);
    chain.Update();
    Run(&chain, 1.0f, out);
    CHECK(Near(out, 3.0f * 0.5f + 0.5f * 3.75f));
    CHECK(par->FindParameterById(BlockEffect::kDryLevelId)->IsInternal());
    CHECK(par->FindParameterById(BlockEffect::kBranchGainId + 2) == nullptr);   // Two branches only

    // Envelope follows the named node
    static_cast<Gain*>(g3)->envelope = 0.7f;
    CHECK(Near(chain.GetEnvelopeBrightness(), 0.7f));
}

void TestChainTempo() {
    ChainEffect chain(Sample(), Create);
    chain.Init(48000.0f);
    Effect* g1 = chain.GetNode(1);
    auto* time = static_cast<TimeParameter*>(chain.FindParameterById(2));
    EffectParameter* tempo = chain.FindParameterById(3);
    EffectParameter* mode = chain.FindParameterById(1);

    // Tap tempo sets the tempo control, and the mapping passes it on
    chain.SetTempo(2.0f);  // 120 -> 120 BPM; use another
    chain.SetTempo(2.5f);
    chain.Update();
    CHECK(Near(tempo->GetValue(), 150.0f));
    CHECK(Near(g1->FindParameterById(6)->GetValue(), 150.0f));
    CHECK(static_cast<Gain*>(g1)->tapped == 2);   // Children still get SetTempo
    CHECK(Near(time->GetValue(), 500.0f));          // Linked: the time is untouched

    // In tempo mode the time row shows and edits the tempo
    mode->SetValue(1.0f);
    CHECK(time->GetDisplayMode() == TimeDisplayMode::TEMPO_BPM);
    char text[16];
    time->GetValueAsString(text, sizeof(text));
    CHECK(std::strcmp(text, "150.0") == 0);
    time->Decrement(2);  // Not reversed: CCW raises the BPM
    CHECK(Near(tempo->GetValue(), 151.0f));
    CHECK(Near(time->GetValue(), 500.0f));
}

void TestChainFailures() {
    Spec s = Sample();
    std::snprintf(s.nodes[3].key, kKeyLen, "nothing");
    ChainEffect unknown(s, Create);
    unknown.Init(48000.0f);
    CHECK(!unknown.IsValid() && std::strstr(unknown.GetError(), "nothing") != nullptr);
    float out = 0.0f;
    Run(&unknown, 0.3f, out);
    CHECK(Near(out, 0.3f));  // Passes audio through

    s = Sample();
    s.fixed.push_back({3, 9, 1.0f});  // No parameter 9
    ChainEffect badFixed(s, Create);
    badFixed.Init(48000.0f);
    CHECK(!badFixed.IsValid());

    s = Sample();
    s.mappings.push_back(Map(0, 0, 1));  // A control as a target: not allowed
    ChainEffect toControl(s, Create);
    toControl.Init(48000.0f);
    CHECK(!toControl.IsValid());

    s = Sample();
    s.mappings.push_back(Map(0, 2, BlockEffect::kDryLevelId));  // A block parameter: allowed
    ChainEffect toBlock(s, Create);
    toBlock.Init(48000.0f);
    CHECK(toBlock.IsValid());
    CHECK(Near(toBlock.GetNode(2)->FindParameterById(BlockEffect::kDryLevelId)->GetValue(), 0.5f));

    Spec bad = Sample();
    bad.nodes[1].parent = 3;
    ChainEffect invalid(bad, Create);
    invalid.Init(48000.0f);
    CHECK(!invalid.IsValid());
}

void TestChainSounds() {
    // A parallel root: its block parameters are on node 0 with the controls
    Spec s = Sample();
    s.nodes = {MakeNode(NodeKind::Parallel, kNone), MakeNode(NodeKind::Effect, 0, "gain"),
               MakeNode(NodeKind::Effect, 0, "gain")};
    s.fixed = {{0, BlockEffect::kDryLevelId, 0.0f}};
    s.mappings = {Map(0, 1, 0)};
    s.envelopeNode = kNone;
    ChainEffect chain(s, Create);
    chain.Init(48000.0f);
    CHECK(chain.IsValid());
    EffectParameter* dry = chain.FindParameterById(BlockEffect::kDryLevelId);
    CHECK(dry && dry->IsInternal() && Near(dry->GetValue(), 0.0f));

    // Applying a sound resets the controls but not the block settings
    config::Sound sound;
    std::strcpy(sound.chain, "sample");
    sound.schemaVersion = 3;
    sound.values = {{0, 0, 0.2f}};
    chain.FindParameterById(2)->SetValue(900.0f);
    ApplySound(sound, &chain);
    CHECK(Near(chain.FindParameterById(0)->GetValue(), 0.2f));
    CHECK(Near(chain.FindParameterById(2)->GetValue(), 500.0f));   // Default
    CHECK(Near(dry->GetValue(), 0.0f));                              // Kept

    // A sound may not set an internal parameter
    std::vector<Effect*> effects = {&chain};
    CHECK(CheckSound(sound, effects) == SoundCheck::Ok);
    sound.values[0].id = BlockEffect::kDryLevelId;
    CHECK(CheckSound(sound, effects) == SoundCheck::BadValue);
}

void TestCompoundMixingUnchanged() {
    // A parallel CompoundEffect at its defaults mixes as before: dry + sum
    BlockEffect block(RoutingMode::PARALLEL);
    block.AddChild(new Gain());
    block.AddChild(new Gain());
    block.Init(48000.0f);
    block.Update();
    float out = 0.0f;
    Run(&block, 1.0f, out);
    CHECK(Near(out, 1.0f + 2.0f + 2.0f));
    BlockEffect series(RoutingMode::SERIES);
    series.AddChild(new Gain());
    series.Init(48000.0f);
    CHECK(series.GetParameterCount() == 0);
}

// ---- Split blocks (protocol version 20) ---------------------------------------

const Node kGain = MakeNode(NodeKind::Effect, 0, "gain");

Spec TreeOf(std::vector<Node> nodes) {
    Spec s;
    std::snprintf(s.key, sizeof(s.key), "split_test");
    std::snprintf(s.name, sizeof(s.name), "Split Test");
    s.nodes = std::move(nodes);
    return s;
}

void TestSplitRecords() {
    const auto S = NodeKind::Series, P = NodeKind::Parallel, D = NodeKind::Split;
    auto check = [](std::vector<Node> nodes) { return Validate(TreeOf(std::move(nodes))); };
    auto gain = [](uint8_t parent) { return MakeNode(NodeKind::Effect, parent, "gain"); };
    // Allowed: as the root, inside blocks, one after another, with dry sides
    CHECK(check({MakeNode(D, kNone), gain(0), gain(0)}) == Error::None);
    CHECK(check({MakeNode(S, kNone), gain(0), MakeNode(D, 0), gain(2), gain(2), gain(0)}) == Error::None);
    CHECK(check({MakeNode(P, kNone), MakeNode(D, 0), gain(1), gain(1), gain(0)}) == Error::None);
    CHECK(check({MakeNode(S, kNone), MakeNode(D, 0), gain(1), gain(1), MakeNode(D, 0), gain(4), gain(4)}) == Error::None);
    CHECK(check({MakeNode(D, kNone), gain(0), MakeNode(S, 0)}) == Error::None);
    CHECK(check({MakeNode(D, kNone), MakeNode(S, 0), MakeNode(S, 0)}) == Error::None);
    CHECK(check({MakeNode(D, kNone), MakeNode(P, 0), gain(1), gain(1), MakeNode(S, 0), gain(4)}) == Error::None);
    // Refused: not two sides, or a split in a split at any depth
    CHECK(check({MakeNode(D, kNone)}) == Error::BadTree);
    CHECK(check({MakeNode(D, kNone), gain(0)}) == Error::BadTree);
    CHECK(check({MakeNode(D, kNone), gain(0), gain(0), gain(0)}) == Error::BadTree);
    CHECK(check({MakeNode(D, kNone), gain(0), MakeNode(D, 0), gain(2), gain(2)}) == Error::BadTree);
    CHECK(check({MakeNode(D, kNone), gain(0), MakeNode(S, 0), MakeNode(P, 2), MakeNode(D, 3), gain(4), gain(4)}) == Error::BadTree);
    // Refused: an empty block that is not a side, or not a series block
    CHECK(check({MakeNode(S, kNone)}) == Error::BadTree);
    CHECK(check({MakeNode(S, kNone), MakeNode(S, 0)}) == Error::BadTree);
    CHECK(check({MakeNode(D, kNone), gain(0), MakeNode(P, 0)}) == Error::BadTree);
    CHECK(check({MakeNode(D, kNone), gain(0), MakeNode(S, 0), MakeNode(S, 2)}) == Error::BadTree);
    // A kind this firmware does not know
    CHECK(check({MakeNode(static_cast<NodeKind>(4), kNone), gain(0), gain(0)}) == Error::BadTree);

    Spec s = TreeOf({MakeNode(S, kNone), MakeNode(D, 0), gain(1), MakeNode(S, 1)});
    std::vector<uint8_t> record = EncodeSpec(s);
    Spec back;
    CHECK(Decode(record.data(), record.size(), back) == Error::None);
    CHECK(record[0] == kFormatPlain);  // A split does not change the record's format
    CHECK(back.nodes.size() == 4 && back.nodes[1].kind == D && back.nodes[3].kind == S && back.nodes[3].parent == 1);
}

void RunStereo(Effect* e, float inL, float inR, float& outL, float& outR) {
    e->Update();
    e->ProcessStereo(&inL, &inR, &outL, &outR, 1);
}

void TestSplitProcessing() {
    // Left x (1 + 0.5), right x (1 + 0.25)
    const auto D = NodeKind::Split, S = NodeKind::Series;
    Spec s = TreeOf({MakeNode(D, kNone), kGain, kGain});
    s.fixed = {{1, 0, 0.5f}, {2, 0, 0.25f}};
    s.controls = {ValueControl(0, "Balance", 0.0f, 1.0f, 1.0f)};
    ChainEffect chain(s, Create);
    chain.Init(48000.0f);
    CHECK(chain.IsValid() && chain.GetRoutingMode() == RoutingMode::SPLIT);
    float l = 0.0f, r = 0.0f;
    RunStereo(&chain, 1.0f, 10.0f, l, r);
    CHECK(Near(l, 1.5f) && Near(r, 12.5f));
    // Neither side reaches the other
    RunStereo(&chain, 1.0f, 0.0f, l, r);
    CHECK(Near(l, 1.5f) && r == 0.0f);
    RunStereo(&chain, 0.0f, 1.0f, l, r);
    CHECK(l == 0.0f && Near(r, 1.25f));
    // The amp build: one input to both sides, and their average
    float out = 0.0f;
    Run(&chain, 1.0f, out);
    CHECK(Near(out, 0.5f * (1.5f + 1.25f)));

    // Settings: internal, on the root beside the controls, with the
    // document's ranges
    EffectParameter* mix = chain.FindParameterById(BlockEffect::kMixToMonoId);
    EffectParameter* left = chain.FindParameterById(BlockEffect::kBranchGainId);
    EffectParameter* right = chain.FindParameterById(BlockEffect::kBranchGainId + 1);
    CHECK(mix && left && right && mix->IsInternal() && left->IsInternal() && right->IsInternal());
    if (!mix || !left || !right) return;
    CHECK(BlockEffect::kMixToMonoId == 129 && BlockEffect::kBranchGainId == 144);
    CHECK(mix->GetValue() == 0.0f && mix->GetMax() == 1.0f);
    CHECK(left->GetValue() == 1.0f && left->GetMin() == 0.0f && left->GetMax() == 2.0f && right->GetMax() == 2.0f);
    CHECK(chain.GetParameterCount() == 4 && !chain.FindParameterById(BlockEffect::kDryLevelId));
    left->SetValue(2.0f);
    right->SetValue(0.0f);
    RunStereo(&chain, 1.0f, 1.0f, l, r);
    CHECK(Near(l, 3.0f) && r == 0.0f);
    // The levels come before the average, on both builds
    mix->SetValue(1.0f);
    RunStereo(&chain, 1.0f, 1.0f, l, r);
    CHECK(Near(l, 1.5f) && l == r);
    Run(&chain, 1.0f, out);
    CHECK(Near(out, 1.5f));
    mix->SetValue(0.0f);
    Run(&chain, 1.0f, out);
    CHECK(Near(out, 1.5f));  // Mix to mono changes nothing in mono

    // A control drives a split's setting; a fixed value sets another
    s.fixed.push_back({0, BlockEffect::kMixToMonoId, 1.0f});
    s.mappings = {Map(0, 0, BlockEffect::kBranchGainId + 1)};
    ChainEffect mapped(s, Create);
    mapped.Init(48000.0f);
    CHECK(mapped.IsValid());
    mapped.FindParameterById(0)->SetValue(0.0f);
    RunStereo(&mapped, 1.0f, 1.0f, l, r);
    CHECK(Near(l, 0.75f) && l == r);
    // It has no dry level, and only two levels
    for (uint8_t id : {uint8_t{128}, uint8_t{146}, uint8_t{176}}) {
        Spec bad = TreeOf({MakeNode(D, kNone), kGain, kGain});
        bad.fixed = {{0, id, 1.0f}};
        ChainEffect refused(bad, Create);
        refused.Init(48000.0f);
        CHECK(!refused.IsValid());
    }

    // Shared effect, then a split with a dry right side, then a stereo
    // effect: series[gain, split[series[gain, gain], dry], gain]
    Spec deep = TreeOf({MakeNode(S, kNone), kGain, MakeNode(D, 0), MakeNode(S, 2), MakeNode(NodeKind::Effect, 3, "gain"),
                        MakeNode(NodeKind::Effect, 3, "gain"), MakeNode(S, 2), kGain});
    ChainEffect wetDry(deep, Create);
    wetDry.Init(48000.0f);
    CHECK(wetDry.IsValid());
    RunStereo(&wetDry, 1.0f, 1.0f, l, r);
    CHECK(Near(l, 16.0f) && Near(r, 4.0f));  // Each gain doubles

    // Split inside a parallel block: added to its dry signal, channel by channel
    Spec branch = TreeOf({MakeNode(NodeKind::Parallel, kNone), MakeNode(D, 0), MakeNode(NodeKind::Effect, 1, "gain"),
                          MakeNode(S, 1)});
    ChainEffect inParallel(branch, Create);
    inParallel.Init(48000.0f);
    RunStereo(&inParallel, 1.0f, 10.0f, l, r);
    CHECK(Near(l, 1.0f + 2.0f) && Near(r, 10.0f + 10.0f));

    // Switched off, it passes both channels through
    chain.SetEnabled(false);
    RunStereo(&chain, 0.3f, 0.7f, l, r);
    CHECK(Near(l, 0.3f) && Near(r, 0.7f));

    // The description's routing, the dry side a series block with no
    // children. Header 6 bytes; the first record is node 0's
    CHECK(wetDry.GetNode(6)->GetRoutingMode() == RoutingMode::SERIES && wetDry.GetNode(6)->GetChildCount() == 0);
    CHECK(wetDry.GetNode(1)->GetRoutingMode() == RoutingMode::NONE);
    std::vector<uint8_t> desc(8192);
    desc.resize(describe::WriteDescription(&wetDry, 0, 0, desc.data(), desc.size()));
    std::vector<int> routing;
    for (size_t pos = 6; pos + 2 < desc.size(); pos += 2u + desc[pos + 1]) {
        if (desc[pos] == describe::kRecordNode) routing.push_back(desc[pos + 4]);
    }
    CHECK((routing == std::vector<int>{1, 0, 3, 1, 0, 0, 1, 0}));
}

} // namespace

int main() {
    TestRecordRoundTrip();
    TestRecordErrors();
    TestChainBuild();
    TestChainTempo();
    TestChainFailures();
    TestChainSounds();
    TestCompoundMixingUnchanged();
    TestSplitRecords();
    TestSplitProcessing();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
