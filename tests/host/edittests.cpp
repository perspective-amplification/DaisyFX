// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
//
// Host tests for editing from the control app and the pedal's controls:
// knob values without side effects, knob pickup, finding a parameter by node
// and ID, and change tracking for VALUES_CHANGED. tests/host/stubs stands in
// for libDaisy. Build and run on a PC, for example:
//   g++ -std=c++20 -I. -Itests/host/stubs tests/host/edittests.cpp core/describe/description.cpp effects/effect.cpp effects/compoundeffect.cpp parameters/*.cpp core/link/cobs.cpp core/link/crc16.cpp core/link/link.cpp core/link/log.cpp -o edittests && ./edittests
// or with MSVC:
//   cl /std:c++20 /EHsc /I. /Itests\host\stubs tests\host\edittests.cpp core\describe\description.cpp effects\effect.cpp effects\compoundeffect.cpp parameters\effectparameter.cpp parameters\enumparameter.cpp parameters\integerparameter.cpp parameters\timeparameter.cpp parameters\valueparameter.cpp core\link\cobs.cpp core\link\crc16.cpp core\link\link.cpp core\link\log.cpp /Fe:edittests.exe && edittests.exe

#include <cstdio>
#include <cstring>
#include <vector>

#include "core/describe/description.h"
#include "core/link/protocol.h"
#include "effects/compoundeffect.h"
#include "parameters/enumparameter.h"
#include "parameters/integerparameter.h"
#include "parameters/valueparameter.h"
#include "ui/knobpickup.h"

using namespace perspective;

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

class Leaf : public Effect {
public:
    Leaf() : Effect("leaf", "Leaf") {}
    void Init(float sampleRate) override {
        sampleRate_ = sampleRate;
        auto* mix = new ValueParameter("K1 Mix", 0.0f, 1.0f, 0.5f);
        mix->BindPotentiometer(0);
        AddParameter(0, mix);
        AddParameter(4, new ValueParameter("K2 Depth", 0.0f, 10.0f, 2.0f));
    }
    void Process(const float* in, float* out, size_t size) override {
        std::memcpy(out, in, size * sizeof(float));
    }
    void Update() override {}
};

class Pair : public CompoundEffect {
public:
    Pair() : CompoundEffect("pair", "Pair", RoutingMode::SERIES) {
        AddEffect(new Leaf());
        AddEffect(new Leaf());
    }
    void Init(float sampleRate) override {
        CompoundEffect::Init(sampleRate);
        AddParameter(7, new ValueParameter("Level", -12.0f, 12.0f, 0.0f));
    }
};

float ReadF32(const uint8_t* p) {
    float v;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

// ValueForKnob() must agree with what turning the knob actually sets
void TestValueForKnob() {
    ValueParameter value("K1 Time", 20.0f, 2000.0f, 100.0f);
    value.BindPotentiometer(0, PotCurve::LOG);
    EnumParameter options("K5 Sub", {"a", "b", "c", "d", "e"}, 2);
    options.BindPotentiometer(4, PotCurve::LIN);
    IntegerParameter steps("K6 Steps", 1, 16, 4);
    steps.BindPotentiometer(5, PotCurve::SQUARED);

    bool valueMatches = true, enumMatches = true, integerMatches = true;
    for (int i = 0; i <= 100; ++i) {
        float pos = i / 100.0f;
        float predicted = value.ValueForKnob(pos);
        value.SetNormalizedValueWithCurve(pos);
        valueMatches = valueMatches && predicted == value.GetValue();

        predicted = options.ValueForKnob(pos);
        options.SetNormalizedValueWithCurve(pos);
        enumMatches = enumMatches && predicted == options.GetValue();

        predicted = steps.ValueForKnob(pos);
        steps.SetNormalizedValueWithCurve(pos);
        integerMatches = integerMatches && predicted == steps.GetValue();
    }
    CHECK(valueMatches);
    CHECK(enumMatches);
    CHECK(integerMatches);

    // Asking does not change the value
    options.SetSelectedIndex(1);
    options.ValueForKnob(1.0f);
    CHECK(options.GetSelectedIndex() == 1);
    CHECK(options.ValueForKnob(0.0f) == 0.0f);
    CHECK(options.ValueForKnob(1.0f) == 4.0f);
}

void TestKnobPickup() {
    KnobPickup pickup;
    CHECK(pickup.IsCaught());  // In control until armed
    CHECK(pickup.Offer(0.9f, 0.2f, 0.01f));

    // Approaching from below, then passing through
    pickup.Arm();
    CHECK(!pickup.IsCaught());
    CHECK(!pickup.Offer(0.10f, 0.5f, 0.01f));
    CHECK(!pickup.Offer(0.30f, 0.5f, 0.01f));
    CHECK(pickup.Offer(0.60f, 0.5f, 0.01f));   // Passed 0.5
    CHECK(pickup.Offer(0.10f, 0.5f, 0.01f));   // Stays caught

    // Approaching from above, reaching within tolerance
    pickup.Arm();
    CHECK(!pickup.Offer(0.90f, 0.5f, 0.01f));
    CHECK(pickup.Offer(0.505f, 0.5f, 0.01f));

    // The first movement after arming cannot count as passing through,
    // whatever the knob did before
    pickup.Arm();
    CHECK(!pickup.Offer(0.9f, 0.5f, 0.01f));
    pickup.Arm();
    CHECK(!pickup.Offer(0.1f, 0.5f, 0.01f));
    CHECK(!pickup.Offer(0.2f, 0.5f, 0.01f));

    // Enum and integer values: equal counts as reached
    pickup.Arm();
    CHECK(!pickup.Offer(0.0f, 2.0f, 0.5f));
    CHECK(!pickup.Offer(1.0f, 2.0f, 0.5f));
    CHECK(pickup.Offer(2.0f, 2.0f, 0.5f));
    pickup.Arm();
    CHECK(!pickup.Offer(4.0f, 2.0f, 0.5f));
    CHECK(pickup.Offer(1.0f, 2.0f, 0.5f));    // Jumped past 2
}

// Two parameters on one knob each have their own pickup (protocol version
// 13): the knob takes each only once it reaches that one's value
void TestSharedKnobPickup() {
    int a = 0, b = 0;  // Stand-ins for two parameters' addresses
    KnobPickups pickups;
    pickups.ArmAll();  // An effect or sound change
    // a is at 0.3 and b at 0.7: turning up from 0 catches a first
    CHECK(!pickups.Offer(&a, 0.10f, 0.3f, 0.01f) && !pickups.Offer(&b, 0.10f, 0.7f, 0.01f));
    CHECK(pickups.Offer(&a, 0.40f, 0.3f, 0.01f));    // Passed 0.3
    CHECK(!pickups.Offer(&b, 0.40f, 0.7f, 0.01f));   // Not yet 0.7
    CHECK(pickups.Offer(&a, 0.80f, 0.40f, 0.01f));   // a follows the knob
    CHECK(pickups.Offer(&b, 0.80f, 0.7f, 0.01f));    // Passed 0.7

    // The app sets b: only b is armed again
    pickups.Arm(&b);
    CHECK(pickups.Offer(&a, 0.20f, 0.80f, 0.01f));
    CHECK(!pickups.Offer(&b, 0.20f, 0.9f, 0.01f));

    // An effect change arms both
    pickups.ArmAll();
    CHECK(!pickups.Offer(&a, 0.20f, 0.5f, 0.01f) && !pickups.Offer(&b, 0.20f, 0.5f, 0.01f));

    // Past its capacity a parameter applies directly
    pickups.ArmAll();
    int many[KnobPickups::kCapacity + 1];
    for (size_t i = 0; i < KnobPickups::kCapacity; i++) CHECK(!pickups.Offer(&many[i], 0.0f, 0.5f, 0.01f));
    CHECK(pickups.Offer(&many[KnobPickups::kCapacity], 0.0f, 0.5f, 0.01f));
}

void TestFindParameter() {
    Pair pair;
    pair.Init(48000.0f);
    CHECK(describe::FindParameter(&pair, 0, 7) == pair.GetParameter(0));
    CHECK(describe::FindParameter(&pair, 1, 0) == pair.GetChild(0)->GetParameter(0));
    CHECK(describe::FindParameter(&pair, 2, 4) == pair.GetChild(1)->GetParameter(1));
    CHECK(describe::FindParameter(&pair, 0, 0) == nullptr);  // ID 0 is a child's
    CHECK(describe::FindParameter(&pair, 3, 0) == nullptr);  // No such node
    CHECK(describe::FindParameter(&pair, 1, 9) == nullptr);  // No such ID
    CHECK(describe::FindParameter(nullptr, 0, 0) == nullptr);
}

void TestValueTracker() {
    Pair pair;
    pair.Init(48000.0f);
    EffectParameter* level = pair.GetParameter(0);
    EffectParameter* childDepth = pair.GetChild(1)->GetParameter(1);
    EffectParameter* childMix = pair.GetChild(0)->GetParameter(0);

    uint8_t buf[link::kMaxPayload];
    describe::ValueTracker tracker;
    CHECK(tracker.WriteChanges(3, buf, sizeof(buf)) == 0);  // Not tracking

    tracker.Reset(&pair);
    CHECK(tracker.GetEffect() == &pair);
    CHECK(tracker.WriteChanges(3, buf, sizeof(buf)) == 0);  // Nothing changed

    // Changes in node 0 and a child, reported in parameter record order
    childDepth->SetValue(7.5f);
    level->SetValue(-3.0f);
    size_t len = tracker.WriteChanges(3, buf, sizeof(buf));
    CHECK(len == 2 + 2 * 6);
    CHECK(buf[0] == 3);
    CHECK(buf[1] == 2);
    CHECK(buf[2] == 0 && buf[3] == 7 && ReadF32(buf + 4) == -3.0f);
    CHECK(buf[8] == 2 && buf[9] == 4 && ReadF32(buf + 10) == 7.5f);

    // Not committed (the message was not sent): written again
    CHECK(tracker.WriteChanges(3, buf, sizeof(buf)) == len);
    tracker.Commit();
    CHECK(tracker.WriteChanges(3, buf, sizeof(buf)) == 0);

    // A change the app made itself is not echoed
    childMix->SetValue(0.25f);
    tracker.Note(childMix);
    CHECK(tracker.WriteChanges(3, buf, sizeof(buf)) == 0);

    // A full buffer: the rest follow in the next message
    level->SetValue(1.0f);
    childMix->SetValue(0.75f);
    len = tracker.WriteChanges(3, buf, 2 + 6);
    CHECK(len == 8);
    CHECK(buf[1] == 1 && buf[3] == 7);
    tracker.Commit();
    len = tracker.WriteChanges(3, buf, 2 + 6);
    CHECK(len == 8);
    CHECK(buf[1] == 1 && buf[2] == 1 && buf[3] == 0 && ReadF32(buf + 4) == 0.75f);
    tracker.Commit();
    CHECK(tracker.WriteChanges(3, buf, sizeof(buf)) == 0);
    CHECK(tracker.WriteChanges(3, buf, 1) == 0);  // Too small for anything

    tracker.Reset(nullptr);
    level->SetValue(5.0f);
    CHECK(tracker.GetEffect() == nullptr);
    CHECK(tracker.WriteChanges(3, buf, sizeof(buf)) == 0);
}

} // namespace

int main() {
    TestValueForKnob();
    TestKnobPickup();
    TestSharedKnobPickup();
    TestFindParameter();
    TestValueTracker();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
