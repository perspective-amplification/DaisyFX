// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2025-2026 Oliver Gardiner
#include "effect.h"
#include "../controls.h"
#include "../core/link/log.h"

using namespace perspective;

Effect::Effect(const char* key, const char* name)
    : key_(key)
    , name_(name)
    , schemaVersion_(1)
    , enabled_(true)
    , wetOnly_(false)
    , metronomeEnabled_(false)
    , keyInput_(nullptr)
    , keySize_(0)
    , sampleRate_(48000.0f)
    , tempo_(0.0f)
{
}

void Effect::SetKeyInput(const float* key, size_t size) {
    keyInput_ = key;
    keySize_ = size;
}

Effect::~Effect() {
    for (auto* p : parameters_) {
        delete p;
    }
}

void Effect::ProcessStereo(const float* inL, const float* inR, float* outL, float* outR, size_t size) {
    // Default implementation: process left and right channels separately
    Process(inL, outL, size);
    Process(inR, outR, size);
}

void Effect::SetTempo(float tempo) {
    tempo_ = tempo;
}

void Effect::SetMetronomeEnabled(bool enabled) {
    metronomeEnabled_ = enabled;
}

bool Effect::GetMetronomeEnabled() const {
    return metronomeEnabled_;
}

void Effect::SetMetronomeLevel(float level) {
    // Base class no-op; TempoEffect overrides
}

float Effect::GetTempoPulseBrightness() const {
    return 0.0f;
}

float Effect::GetEnvelopeBrightness() const {
    return 0.0f;
}

bool Effect::UsesExpressionPedal() const {
    return false;
}

void Effect::OnSelected() {
}

void Effect::OnDeselected() {
}

void Effect::MarkAudioStale() {
}

size_t Effect::StaleAudioBytes() const {
    return 0;
}

size_t Effect::ClearStaleAudio(size_t) {
    return 0;
}

void Effect::AddParameter(uint8_t id, EffectParameter* param) {
    if (param) {
        if (FindParameterById(id)) {
            logging::Error("%s: duplicate parameter ID %u", key_, static_cast<unsigned>(id));
        }
        param->SetId(id);
        // Auto-assign displayIndex if not explicitly set (i.e., if it's -2)
        if (param->GetDisplayIndex() == -2) {
            // Find the highest displayIndex currently in use (excluding -1 and -2)
            int maxDisplayIndex = -1;
            for (const auto* p : parameters_) {
                if (p && p->GetDisplayIndex() >= 0 && p->GetDisplayIndex() > maxDisplayIndex) {
                    maxDisplayIndex = p->GetDisplayIndex();
                }
            }
            // Assign the next sequential displayIndex; hidden once the rows
            // the display scrolls through are used up (protocol version 17)
            int next = maxDisplayIndex + 1;
            param->SetDisplayIndex(next < NUM_PARAMETER_ROWS ? next : -1);
        } else if (param->GetDisplayIndex() >= NUM_PARAMETER_ROWS) {
            // Past the rows the display scrolls through: not shown
            logging::Warn("%s: %s has no display row", key_, param->GetName());
            param->SetDisplayIndex(-1);
        }
        parameters_.push_back(param);
    }
}

const char* Effect::GetName() const {
    return name_;
}

const char* Effect::GetTypeKey() const {
    return key_;
}

uint16_t Effect::GetSchemaVersion() const {
    return schemaVersion_;
}

void Effect::SetSchemaVersion(uint16_t version) {
    schemaVersion_ = version;
}

size_t Effect::GetChildCount() const {
    return 0;
}

Effect* Effect::GetChild(size_t index) const {
    return nullptr;
}

RoutingMode Effect::GetRoutingMode() const {
    return RoutingMode::SERIES;
}

EffectParameter* Effect::FindParameterById(uint8_t id) {
    for (auto* p : parameters_) {
        if (p && p->GetId() == id) return p;
    }
    return nullptr;
}

void Effect::SetEnabled(bool enabled) {
    enabled_ = enabled;
}

bool Effect::IsEnabled() const {
    return enabled_;
}

void Effect::SetWetOnly(bool wetOnly) {
    wetOnly_ = wetOnly;
}

bool Effect::IsWetOnly() const {
    return wetOnly_;
}

EffectParameter* Effect::GetParameter(size_t index) {
    if (index < parameters_.size()) {
        return parameters_[index];
    }
    return nullptr;
}

size_t Effect::GetParameterCount() const {
    return parameters_.size();
}

void Effect::SetDisplayUpdateCallback(std::function<void(EffectParameter*, size_t)> callback) {
    displayUpdateCallback_ = callback;
}

void Effect::RequestParameterDisplayUpdate(size_t parameterIndex) {
    if (displayUpdateCallback_ && parameterIndex < parameters_.size()) {
        EffectParameter* param = parameters_[parameterIndex];
        // Only trigger callback if parameter is visible (displayIndex >= 0)
        if (param && param->GetDisplayIndex() >= 0) {
            displayUpdateCallback_(param, param->GetDisplayIndex());
        }
    }
}

bool Effect::HasTempoMode() const {
    return false;
}
