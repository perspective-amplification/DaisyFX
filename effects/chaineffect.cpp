// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#include "chaineffect.h"

#include "metronome.h"

#include "../parameters/enumparameter.h"
#include "../parameters/integerparameter.h"
#include "../parameters/timeparameter.h"
#include "../parameters/valueparameter.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

using namespace perspective;

namespace {

char* CopyText(const char* text) {
    size_t n = std::strlen(text);
    char* copy = new char[n + 1];
    std::memcpy(copy, text, n + 1);
    return copy;
}

RoutingMode BlockMode(chain::NodeKind kind) {
    switch (kind) {
        case chain::NodeKind::Parallel: return RoutingMode::PARALLEL;
        case chain::NodeKind::Split:    return RoutingMode::SPLIT;
        default:                        return RoutingMode::SERIES;
    }
}

RoutingMode RootMode(const chain::Spec& spec) {
    return spec.nodes.empty() ? RoutingMode::SERIES : BlockMode(spec.nodes[0].kind);
}

// The delays' range, whatever range a chain gives its tempo control
constexpr float kMinBpm = 30.0f;
constexpr float kMaxBpm = 300.0f;

int DisplayIndex(uint8_t row) {
    if (row == chain::kRowHidden) return -1;
    if (row == chain::kRowAuto) return -2;
    return row;
}

} // namespace

ChainEffect::ChainEffect(const chain::Spec& spec, CreateFn create)
    : BlockEffect(CopyText(spec.key), CopyText(spec.name), RootMode(spec))
    , spec_(spec)
    , create_(create) {
    SetSchemaVersion(spec.schemaVersion);
}

ChainEffect::~ChainEffect() {
    // Children are deleted by CompoundEffect; parameters by Effect, after
    // this destructor, so they must not use the strings at that point.
    for (const char** list : optionLists_) delete[] list;
    for (char* s : strings_) delete[] s;
    delete[] const_cast<char*>(key_);
    delete[] const_cast<char*>(name_);
}

const char* ChainEffect::Keep(const char* text) {
    char* copy = CopyText(text);
    strings_.push_back(copy);
    return copy;
}

void ChainEffect::Fail(const char* error) {
    if (valid_) {
        valid_ = false;
        std::snprintf(error_, sizeof(error_), "%s", error);
    }
}

bool ChainEffect::BuildTree() {
    if (chain::Validate(spec_) != chain::Error::None) {
        Fail("invalid record");
        return false;
    }
    nodes_.assign(spec_.nodes.size(), nullptr);
    nodes_[0] = this;
    for (size_t i = 1; i < spec_.nodes.size(); i++) {
        const chain::Node& node = spec_.nodes[i];
        Effect* effect = nullptr;
        if (node.kind == chain::NodeKind::Effect) {
            effect = create_ ? create_(node.key) : nullptr;
            if (!effect) {
                char message[40];
                std::snprintf(message, sizeof(message), "unknown effect %s", node.key);
                Fail(message);
                return false;
            }
        } else {
            effect = new BlockEffect(BlockMode(node.kind));
        }
        nodes_[i] = effect;
        // The parent is a block that already exists: a record is in pre-order
        static_cast<BlockEffect*>(nodes_[node.parent])->AddChild(effect);
    }
    return true;
}

bool ChainEffect::AddControls() {
    std::vector<EffectParameter*> made(spec_.controls.size(), nullptr);
    for (size_t i = 0; i < spec_.controls.size(); i++) {
        const chain::Control& c = spec_.controls[i];
        const char* name = Keep(c.name);
        const int row = DisplayIndex(c.displayRow);
        EffectParameter* p = nullptr;
        switch (c.kind) {
            case 0:
                p = new ValueParameter(name, c.min, c.max, c.def, row);
                break;
            case 1: {
                const char** options = new const char*[c.optionCount];
                optionLists_.push_back(options);
                bool hasLabels = false;
                for (size_t o = 0; o < c.optionCount; o++) {
                    options[o] = Keep(c.options[o].display);
                    hasLabels = hasLabels || c.options[o].label[0] != '\0';
                }
                auto* e = new EnumParameter(name, options, c.optionCount, static_cast<int>(c.def), row);
                if (hasLabels) {
                    const char** labels = new const char*[c.optionCount];
                    optionLists_.push_back(labels);
                    for (size_t o = 0; o < c.optionCount; o++) {
                        labels[o] = c.options[o].label[0] ? Keep(c.options[o].label) : options[o];
                    }
                    e->SetOptionLabels(labels);
                }
                e->SetWrap((c.flags & chain::kControlWrap) != 0);
                p = e;
                break;
            }
            case 2:
                p = new TimeParameter(name, c.min, c.max, c.def, c.altName[0] ? Keep(c.altName) : nullptr, row);
                break;
            case 3:
                p = new IntegerParameter(name, static_cast<int>(c.min), static_cast<int>(c.max),
                                         static_cast<int>(c.def), row);
                break;
            default:
                Fail("bad control kind");
                return false;
        }
        // On a knob or none (Validate() refuses any other binding); E2's
        // step and direction apply whatever the binding
        if (c.binding == 1) p->BindPotentiometer(c.control, static_cast<PotCurve>(c.curve));
        p->SetStepSize(c.step);
        p->SetReversed((c.flags & chain::kControlReversed) != 0);
        if (c.macroRole != 0) {
            p->SetMacroRole(static_cast<MacroRole>(c.macroRole), (c.flags & chain::kControlPrimary) != 0);
        }
        if (c.flags & chain::kControlScaled) {
            p->SetDisplayType(DisplayType::SCALED);
            p->SetScaleFactor(c.scale);
        }
        made[i] = p;
        AddParameter(c.id, p);
    }

    // Time controls: mode toggles and tempo links, once every control exists
    for (size_t i = 0; i < spec_.controls.size(); i++) {
        const chain::Control& c = spec_.controls[i];
        if (c.kind != 2) continue;
        auto* time = static_cast<TimeParameter*>(made[i]);
        if (c.modeToggle != chain::kNone) {
            time->SetModeToggle(static_cast<EnumParameter*>(FindParameterById(c.modeToggle)));
        }
        if (c.tempoLink != chain::kNone) time->SetTempoParameter(FindParameterById(c.tempoLink));
        for (size_t index = 0; index < GetParameterCount(); index++) {
            if (GetParameter(index) == time) {
                timeControls_.push_back({index, time->GetDisplayMode() == TimeDisplayMode::TEMPO_BPM});
            }
        }
    }
    if (spec_.tempoControl != chain::kNone) tempoControl_ = FindParameterById(spec_.tempoControl);
    return true;
}

EffectParameter* ChainEffect::FindTarget(uint8_t node, uint8_t id) const {
    Effect* effect = GetNode(node);
    if (!effect) return nullptr;
    // On node 0, only the root block's parameters, not the chain's controls:
    // mappings go from controls to the tree
    if (node == 0 && id <= chain::kMaxControlId) return nullptr;
    return effect->FindParameterById(id);
}

bool ChainEffect::Resolve() {
    char message[40];
    // Every inner parameter is editable but those the chain sets, below
    for (size_t n = 1; n < nodes_.size(); n++) {
        for (size_t i = 0; i < nodes_[n]->GetParameterCount(); i++) {
            EffectParameter* p = nodes_[n]->GetParameter(i);
            if (p) p->SetInnerEditable(!p->IsInternal());
        }
    }
    for (const chain::Fixed& f : spec_.fixed) {
        EffectParameter* target = FindTarget(f.node, f.id);
        if (!target) {
            std::snprintf(message, sizeof(message), "no parameter %u on node %u", f.id, f.node);
            Fail(message);
            return false;
        }
        target->SetValue(f.value);
        target->SetInnerEditable(false);  // The chain's; not saved in sounds or set by the app
    }
    for (const chain::Mapping& m : spec_.mappings) {
        ResolvedMapping r{};
        r.control = FindParameterById(m.control);
        r.target = FindTarget(m.node, m.id);
        r.condition = m.condControl != chain::kNone ? FindParameterById(m.condControl) : nullptr;
        r.conditionOption = static_cast<float>(m.condOption);
        r.kind = m.kind;
        r.scale = m.scale;
        r.offset = m.offset;
        if (!r.control || !r.target) {
            std::snprintf(message, sizeof(message), "no parameter %u on node %u", m.id, m.node);
            Fail(message);
            return false;
        }
        r.target->SetInnerEditable(false);  // Even if conditional: the chain sets it in some modes
        mappings_.push_back(r);
    }
    // Tap tempo sets every tempo effect's tempo; the tempo carries over
    // between sounds rather than being saved in them
    for (size_t n = 1; n < nodes_.size(); n++) {
        if (EffectParameter* tempo = nodes_[n]->GetTempoParameter()) tempo->SetInnerEditable(false);
    }
    // Starting values: an editable inner parameter's default in this chain,
    // so applying a sound resets it there and a sound saves it only if it
    // moves from there
    for (const chain::Fixed& s : spec_.starts) {
        EffectParameter* target = FindTarget(s.node, s.id);
        if (!target) {
            std::snprintf(message, sizeof(message), "no parameter %u on node %u", s.id, s.node);
            Fail(message);
            return false;
        }
        if (!target->IsInnerEditable()) {
            std::snprintf(message, sizeof(message), "start: %u on node %u is set", s.id, s.node);
            Fail(message);
            return false;
        }
        ParameterKind kind = target->GetKind();
        bool whole = (kind != ParameterKind::ENUM && kind != ParameterKind::INTEGER) || s.value == std::floor(s.value);
        if (s.value < target->GetMin() || s.value > target->GetMax() || !whole) {
            std::snprintf(message, sizeof(message), "start: %u on node %u out of range", s.id, s.node);
            Fail(message);
            return false;
        }
        target->SetDefault(s.value);
        target->SetValue(s.value);
    }
    return true;
}

void ChainEffect::Init(float sampleRate) {
    sampleRate_ = sampleRate;
    if (BuildTree()) {
        CompoundEffect::Init(sampleRate);  // Initialises the tree
        // The controls first, then the root block's parameters (hidden and
        // internal), so the controls keep their places in the parameter list
        if (AddControls()) {
            AddBlockParameters();
            if (Resolve()) {
                // Its children are initialised, so none is added after this
                if (tempoControl_ && !HasTempoMode()) {
                    metronome_ = std::make_unique<Metronome>();
                    metronome_->Init(sampleRate);
                }
                Update();
            }
        }
    }
    // Built: only the header fields are needed from here on (the controls'
    // option text alone is several KiB)
    std::vector<chain::Node>().swap(spec_.nodes);
    std::vector<chain::Fixed>().swap(spec_.fixed);
    std::vector<chain::Control>().swap(spec_.controls);
    std::vector<chain::Mapping>().swap(spec_.mappings);
    std::vector<chain::Fixed>().swap(spec_.starts);
}

void ChainEffect::Update() {
    if (!valid_) return;
    for (const ResolvedMapping& m : mappings_) {
        if (m.condition && m.condition->GetValue() != m.conditionOption) continue;
        float value = m.control->GetValue();
        if (m.kind == chain::MappingKind::Reciprocal) {
            if (value == 0.0f) continue;
            value = m.offset + m.scale / value;
        } else {
            value = m.offset + m.scale * value;
        }
        m.target->SetValue(value);  // Clamped to the target's range
    }
    // A time control's row changes name and units with its mode
    for (TimeControl& t : timeControls_) {
        auto* time = static_cast<TimeParameter*>(GetParameter(t.index));
        bool tempoMode = time->GetDisplayMode() == TimeDisplayMode::TEMPO_BPM;
        if (tempoMode != t.tempoMode) {
            t.tempoMode = tempoMode;
            RequestParameterDisplayUpdate(t.index);
        }
    }
    BlockEffect::Update();
}

void ChainEffect::Process(const float* in, float* out, size_t size) {
    if (!valid_) {
        std::memcpy(out, in, size * sizeof(float));
        return;
    }
    BlockEffect::Process(in, out, size);
    if (metronome_) {
        for (size_t i = 0; i < size; i++) out[i] += ProcessMetronome();
    }
}

void ChainEffect::ProcessStereo(const float* inL, const float* inR, float* outL, float* outR, size_t size) {
    if (!valid_) {
        std::memcpy(outL, inL, size * sizeof(float));
        std::memcpy(outR, inR, size * sizeof(float));
        return;
    }
    BlockEffect::ProcessStereo(inL, inR, outL, outR, size);
    if (metronome_) {
        for (size_t i = 0; i < size; i++) {
            const float click = ProcessMetronome();
            outL[i] += click;
            outR[i] += click;
        }
    }
}

float ChainEffect::ProcessMetronome() {
    return metronome_->Process(std::clamp(tempoControl_->GetValue(), kMinBpm, kMaxBpm), metronomeEnabled_);
}

void ChainEffect::SetMetronomeLevel(float level) {
    if (metronome_) metronome_->SetLevel(level);
    BlockEffect::SetMetronomeLevel(level);
}

void ChainEffect::SetTempo(float tempoHz) {
    if (tempoControl_ && tempoHz > 0.0f) tempoControl_->SetValue(tempoHz * 60.0f);
    // Children and any time control without a linked tempo, as a compound
    BlockEffect::SetTempo(tempoHz);
}

float ChainEffect::GetEnvelopeBrightness() const {
    Effect* node = spec_.envelopeNode != chain::kNone ? GetNode(spec_.envelopeNode) : nullptr;
    return node && node != this ? node->GetEnvelopeBrightness() : BlockEffect::GetEnvelopeBrightness();
}

float ChainEffect::GetTempoPulseBrightness() const {
    if (metronome_) return metronome_->GetPulseBrightness();
    Effect* node = spec_.pulseNode != chain::kNone ? GetNode(spec_.pulseNode) : nullptr;
    return node && node != this ? node->GetTempoPulseBrightness() : BlockEffect::GetTempoPulseBrightness();
}
