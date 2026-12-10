// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
//
// Host tests for stable parameter IDs, presets by ID and the effect
// description serialiser (core/describe). tests/host/stubs stands in for
// libDaisy. Build and run on a PC, for example:
//   g++ -std=c++20 -I. -Itests/host/stubs tests/host/describetests.cpp core/describe/description.cpp effects/effect.cpp effects/compoundeffect.cpp parameters/*.cpp preset.cpp core/link/cobs.cpp core/link/crc16.cpp core/link/link.cpp core/link/log.cpp -o describetests && ./describetests
// or with MSVC:
//   cl /std:c++20 /EHsc /I. /Itests\host\stubs tests\host\describetests.cpp core\describe\description.cpp effects\effect.cpp effects\compoundeffect.cpp parameters\effectparameter.cpp parameters\enumparameter.cpp parameters\integerparameter.cpp parameters\timeparameter.cpp parameters\valueparameter.cpp preset.cpp core\link\cobs.cpp core\link\crc16.cpp core\link\link.cpp core\link\log.cpp /Fe:describetests.exe && describetests.exe

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "core/describe/description.h"
#include "core/link/protocol.h"
#include "effects/compoundeffect.h"
#include "parameters/enumparameter.h"
#include "parameters/timeparameter.h"
#include "parameters/valueparameter.h"
#include "preset.h"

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

using Bytes = std::vector<uint8_t>;

const char* kGlyphs[8] = {"_", "^", "^ `", "]", "] _", "] `", "] ` `", "\\"};
const char* const kLabels[8] = {"1/16", "1/8", "1/8 dotted", "1/4", "5/16", "1/4 dotted",
                                "1/4 double-dotted", "1/2"};

// A primitive effect with one parameter of each interesting kind
class Leaf : public Effect {
public:
    Leaf() : Effect("leaf", "Leaf") {}
    void Init(float sampleRate) override {
        sampleRate_ = sampleRate;
        auto* mix = new ValueParameter("K1 Mix", 0.0f, 1.0f, 0.5f);
        mix->BindPotentiometer(0);
        mix->SetMacroRole(MacroRole::MIX);
        AddParameter(0, mix);

        auto* subdivision = new EnumParameter("K5 Subdivision", kGlyphs, 8, 3);
        subdivision->SetOptionLabels(kLabels);
        AddParameter(1, subdivision);

        auto* time = new TimeParameter("E1 Time", 10.0f, 2000.0f, 500.0f, "E1 Tempo");
        time->BindEncoder(0, 1.0f);
        AddParameter(2, time);

        auto* mode = new EnumParameter("Tempo Mode", {"Off", "On"}, 0, -1);
        AddParameter(3, mode);
        time->SetModeToggle(mode);
    }
    void Process(const float* in, float* out, size_t size) override {
        std::memcpy(out, in, size * sizeof(float));
    }
    void Update() override {}
};

// A parallel compound of two leaves with one parameter of its own
class Pair : public CompoundEffect {
public:
    Pair() : CompoundEffect("pair", "Pair", RoutingMode::PARALLEL) {
        AddEffect(new Leaf());
        AddEffect(new Leaf());
    }
    void Init(float sampleRate) override {
        CompoundEffect::Init(sampleRate);
        AddParameter(7, new ValueParameter("Level", -12.0f, 12.0f, 0.0f));
    }
};

// Reads the records of a description payload
struct Reader {
    const uint8_t* p;
    size_t len;
    size_t pos = 0;
    uint8_t U8() { return pos < len ? p[pos++] : 0; }
    uint16_t U16() { uint16_t v = U8(); return static_cast<uint16_t>(v | (U8() << 8)); }
    float F32() {
        uint32_t bits = 0;
        for (int i = 0; i < 4; ++i) bits |= static_cast<uint32_t>(U8()) << (8 * i);
        float f;
        std::memcpy(&f, &bits, sizeof(f));
        return f;
    }
    std::string Str() {
        size_t n = U8();
        std::string s(reinterpret_cast<const char*>(p + pos), pos + n <= len ? n : 0);
        pos += n;
        return s;
    }
};

struct NodeRec {
    uint8_t index, parent, routing;
    uint16_t schema;
    std::string key, name;
};

struct ParamRec {
    uint8_t node, id, kind, flags, display, binding, control, macro;
    float min, max, def, value, step;
    std::string plain, name;
    std::vector<std::string> options;
    uint8_t toggle = 0;
};

struct Parsed {
    std::vector<NodeRec> nodes;
    std::vector<ParamRec> params;
    bool ok = true;
};

// Each record is its tag, its length, then its fields: the fields read must
// fill the length exactly (an app skips fields it does not know, but these
// tests know them all)
void ParseRecords(Reader& r, int count, Parsed& out) {
    for (int i = 0; i < count; ++i) {
        uint8_t tag = r.U8();
        size_t end = r.pos + 1 + r.U8();
        if (tag == describe::kRecordNode) {
            NodeRec n;
            n.index = r.U8(); n.parent = r.U8(); n.routing = r.U8(); n.schema = r.U16();
            n.key = r.Str(); n.name = r.Str();
            out.nodes.push_back(n);
        } else if (tag == describe::kRecordParameter) {
            ParamRec p;
            p.node = r.U8(); p.id = r.U8(); p.kind = r.U8(); p.flags = r.U8();
            p.display = r.U8(); p.binding = r.U8(); p.control = r.U8(); p.macro = r.U8();
            p.min = r.F32(); p.max = r.F32(); p.def = r.F32(); p.value = r.F32(); p.step = r.F32();
            p.plain = r.Str(); p.name = r.Str();
            if (p.kind == 1) {
                int n = r.U8();
                for (int k = 0; k < n; ++k) p.options.push_back(r.Str());
            } else if (p.kind == 2) {
                p.toggle = r.U8();
            }
            out.params.push_back(p);
        } else {
            out.ok = false;
            return;
        }
        if (r.pos != end) {
            out.ok = false;
            return;
        }
    }
    if (r.pos != r.len) out.ok = false;
}

Bytes Describe(Effect* e, uint16_t start, size_t cap) {
    Bytes buf(cap);
    size_t n = describe::WriteDescription(e, 4, start, buf.data(), cap);
    buf.resize(n);
    return buf;
}

// Pages through a whole description with buffers of size cap. Returns the
// joined records, or an empty result if paging stalls or a header is wrong.
struct Paged {
    Bytes records;
    uint16_t total = 0;
    int pages = 0;
    bool ok = true;
};

Paged DescribeAll(Effect* e, size_t cap) {
    Paged out;
    uint16_t start = 0;
    do {
        Bytes page = Describe(e, start, cap);
        if (page.size() < 6 || page.size() > cap || page[0] != 4) { out.ok = false; break; }
        uint16_t total = static_cast<uint16_t>(page[1] | (page[2] << 8));
        if (out.pages > 0 && total != out.total) { out.ok = false; break; }
        out.total = total;
        if ((page[3] | (page[4] << 8)) != start) { out.ok = false; break; }
        if (page[5] == 0 && start < total) { out.ok = false; break; }
        out.records.insert(out.records.end(), page.begin() + 6, page.end());
        start = static_cast<uint16_t>(start + page[5]);
        out.pages++;
    } while (start < out.total && out.pages < 100);
    if (start != out.total) out.ok = false;
    return out;
}

void TestPlainNames() {
    struct { const char* name; const char* plain; } cases[] = {
        {"K1 Mix", "Mix"}, {"K5 Subdivision 1", "Subdivision 1"}, {"E2 Perc", "Perc"},
        {"EP Sweep", "Sweep"}, {"Level", "Level"}, {"Kick", "Kick"}, {"K1", "K1"},
        {"K1 ", "K1 "}, {"E Time", "E Time"}, {"Tempo Mode", "Tempo Mode"},
    };
    for (const auto& c : cases) {
        ValueParameter p(c.name, 0.0f, 1.0f, 0.0f);
        CHECK(std::strcmp(p.GetPlainName(), c.plain) == 0);
    }
}

void TestIds() {
    Leaf leaf;
    leaf.Init(48000.0f);
    CHECK(leaf.GetParameterCount() == 4);
    CHECK(leaf.FindParameterById(2) == leaf.GetParameter(2));
    CHECK(leaf.FindParameterById(9) == nullptr);
    CHECK(std::strcmp(leaf.GetTypeKey(), "leaf") == 0);
    CHECK(leaf.GetSchemaVersion() == 1);
    CHECK(leaf.GetChildCount() == 0);
    CHECK(leaf.GetParameter(0)->GetDefault() == 0.5f);

    auto* e = static_cast<EnumParameter*>(leaf.GetParameter(1));
    CHECK(std::strcmp(e->GetOptionName(2), "^ `") == 0);
    CHECK(std::strcmp(e->GetOptionLabel(2), "1/8 dotted") == 0);
    auto* mode = static_cast<EnumParameter*>(leaf.GetParameter(3));
    CHECK(std::strcmp(mode->GetOptionLabel(1), "On") == 0);
    CHECK(std::strcmp(mode->GetOptionLabel(5), "") == 0);
}

void TestEffectList() {
    Leaf leaf;
    Pair pair;
    leaf.Init(48000.0f);
    pair.Init(48000.0f);
    std::vector<Effect*> effects = {&leaf, &pair};

    uint8_t buf[link::kMaxPayload];
    size_t n = describe::WriteEffectList(effects, 0, buf, sizeof(buf));
    Reader r{buf, n};
    CHECK(r.U8() == 2);
    CHECK(r.U8() == 0);
    CHECK(r.U8() == 2);
    CHECK(r.Str() == "leaf");
    CHECK(r.Str() == "Leaf");
    CHECK(r.U8() == 0);
    CHECK(r.U16() == 1);
    CHECK(r.Str() == "pair");
    CHECK(r.Str() == "Pair");
    CHECK(r.U8() == 1);
    CHECK(r.U16() == 1);
    CHECK(r.pos == n);

    // Room for the header and one entry only: the second comes from start 1
    size_t oneEntry = 3 + (1 + 4) + (1 + 4) + 1 + 2;
    n = describe::WriteEffectList(effects, 0, buf, oneEntry + 2);
    CHECK(n == oneEntry);
    CHECK(buf[2] == 1);
    n = describe::WriteEffectList(effects, 1, buf, sizeof(buf));
    CHECK(buf[1] == 1 && buf[2] == 1);
    n = describe::WriteEffectList(effects, 2, buf, sizeof(buf));
    CHECK(n == 3 && buf[2] == 0);
    CHECK(describe::WriteEffectList(effects, 3, buf, sizeof(buf)) == 0);
    CHECK(describe::WriteEffectList(effects, 0, buf, 5) == 0);
}

void TestDescription() {
    Pair pair;
    pair.Init(48000.0f);
    pair.GetChild(1)->GetParameter(0)->SetValue(0.75f);

    Paged all = DescribeAll(&pair, link::kMaxPayload);
    CHECK(all.ok);
    CHECK(all.total == 3 + 1 + 4 + 4);
    Reader r{all.records.data(), all.records.size()};

    Parsed parsed;
    ParseRecords(r, all.total, parsed);
    CHECK(parsed.ok);
    CHECK(parsed.nodes.size() == 3);
    CHECK(parsed.params.size() == 9);
    if (parsed.nodes.size() != 3 || parsed.params.size() != 9) return;

    CHECK(parsed.nodes[0].index == 0 && parsed.nodes[0].parent == describe::kNoIndex);
    CHECK(parsed.nodes[0].routing == describe::kRoutingParallel);
    CHECK(parsed.nodes[0].key == "pair" && parsed.nodes[0].name == "Pair");
    CHECK(parsed.nodes[1].index == 1 && parsed.nodes[1].parent == 0);
    CHECK(parsed.nodes[2].index == 2 && parsed.nodes[2].parent == 0);
    CHECK(parsed.nodes[1].routing == describe::kRoutingNone);
    CHECK(parsed.nodes[1].key == "leaf");

    const ParamRec& level = parsed.params[0];
    CHECK(level.node == 0 && level.id == 7 && level.kind == 0);
    CHECK((level.flags & describe::kParamDerived) == 0);
    CHECK(level.min == -12.0f && level.max == 12.0f && level.def == 0.0f);
    CHECK(level.binding == 0 && level.control == describe::kNoIndex);

    const ParamRec& mix = parsed.params[1];
    CHECK(mix.node == 1 && mix.id == 0);
    CHECK((mix.flags & describe::kParamDerived) != 0);
    CHECK((mix.flags & describe::kParamPrimary) != 0);
    CHECK(mix.binding == 1 && mix.control == 0 && mix.macro == 1);
    CHECK(mix.plain == "Mix" && mix.name == "K1 Mix");
    CHECK(mix.value == 0.5f && mix.def == 0.5f);
    CHECK(mix.display == 0);

    const ParamRec& subdivision = parsed.params[2];
    CHECK(subdivision.kind == 1);
    CHECK((subdivision.flags & describe::kParamWrap) != 0);
    CHECK(subdivision.options.size() == 8);
    if (subdivision.options.size() == 8) CHECK(subdivision.options[3] == "1/4");
    CHECK(subdivision.value == 3.0f);

    const ParamRec& time = parsed.params[3];
    CHECK(time.kind == 2 && time.toggle == 3 && time.binding == 2 && time.step == 1.0f);
    CHECK(time.plain == "Time");

    const ParamRec& mode = parsed.params[4];
    CHECK(mode.display == describe::kNoIndex);
    CHECK(mode.options.size() == 2);

    CHECK(parsed.params[5].node == 2 && parsed.params[5].value == 0.75f);
}

// A stand-in for a chain: any effect with a record is one
class FakeChain : public Pair {
public:
    uint8_t record[700];
    FakeChain() {
        for (size_t i = 0; i < sizeof(record); ++i) record[i] = static_cast<uint8_t>(i * 7);
    }
    const uint8_t* GetChainRecord(size_t& size) const override {
        size = sizeof(record);
        return record;
    }
};

void TestChain() {
    Pair pair;
    pair.Init(48000.0f);
    FakeChain chain;
    chain.Init(48000.0f);
    uint8_t buf[link::kMaxPayload];

    // Not a chain: no record, and not flagged in the effect list
    CHECK(!describe::IsChain(&pair));
    CHECK(describe::WriteChain(&pair, 0, 0, buf, sizeof(buf)) == 0);
    CHECK(describe::IsChain(&chain));
    std::vector<Effect*> effects = {&pair, &chain};
    size_t n = describe::WriteEffectList(effects, 0, buf, sizeof(buf));
    Reader r{buf, n};
    r.U8(); r.U8(); r.U8();
    r.Str(); r.Str();
    CHECK(r.U8() == describe::kListCompound);
    r.U16();
    r.Str(); r.Str();
    CHECK(r.U8() == (describe::kListCompound | describe::kListChain));

    // Paged by byte offset: the pages join to the record
    for (size_t cap : {size_t{16}, size_t{100}, link::kMaxPayload}) {
        Bytes joined;
        uint16_t start = 0;
        int pages = 0;
        bool ok = true;
        while (ok && pages < 200) {
            n = describe::WriteChain(&chain, 9, start, buf, cap);
            Reader h{buf, n};
            ok = n >= 7 && h.U8() == 9 && h.U16() == sizeof(chain.record) && h.U16() == start;
            uint16_t count = h.U16();
            ok = ok && n == 7u + count && count > 0;
            if (!ok) break;
            joined.insert(joined.end(), buf + 7, buf + n);
            start = static_cast<uint16_t>(start + count);
            ++pages;
            if (start == sizeof(chain.record)) break;
        }
        CHECK(ok);
        CHECK(joined.size() == sizeof(chain.record) &&
              std::memcmp(joined.data(), chain.record, joined.size()) == 0);
        if (cap == link::kMaxPayload) CHECK(pages == 2);
    }
    // At the end: an empty page; past it: refused
    n = describe::WriteChain(&chain, 9, sizeof(chain.record), buf, sizeof(buf));
    CHECK(n == 7 && buf[5] == 0 && buf[6] == 0);
    CHECK(describe::WriteChain(&chain, 9, sizeof(chain.record) + 1, buf, sizeof(buf)) == 0);
    CHECK(describe::WriteChain(&chain, 9, 0, buf, 6) == 0);
}

void TestDescriptionPaging() {
    Pair pair;
    pair.Init(48000.0f);
    Paged reference = DescribeAll(&pair, link::kMaxPayload);
    CHECK(reference.ok);
    CHECK(reference.pages > 1);   // Larger than one message
    uint16_t total = reference.total;

    for (size_t cap : {150u, 200u, 300u, 400u}) {
        Paged paged = DescribeAll(&pair, cap);
        CHECK(paged.ok);
        CHECK(paged.pages >= reference.pages);
        CHECK(paged.records == reference.records);
    }

    // Past the end, and a buffer too small for any record
    CHECK(Describe(&pair, total, link::kMaxPayload).size() == 6);
    CHECK(Describe(&pair, static_cast<uint16_t>(total + 1), link::kMaxPayload).empty());
    CHECK(Describe(&pair, 0, 10).empty());
}

void TestValues() {
    Pair pair;
    pair.Init(48000.0f);
    pair.GetParameter(0)->SetValue(3.0f);
    pair.GetChild(1)->GetParameter(2)->SetValue(750.0f);

    uint8_t buf[link::kMaxPayload];
    size_t n = describe::WriteValues(&pair, 9, 0, buf, sizeof(buf));
    Reader r{buf, n};
    CHECK(r.U8() == 9);
    CHECK(r.U16() == 9);
    CHECK(r.U16() == 0);
    CHECK(r.U8() == 9);
    CHECK(r.U8() == 0 && r.U8() == 7 && r.F32() == 3.0f);
    for (int i = 0; i < 4; ++i) { r.U8(); r.U8(); r.F32(); }   // Node 1
    CHECK(r.U8() == 2 && r.U8() == 0 && r.F32() == 0.5f);
    r.U8(); r.U8(); r.F32();
    CHECK(r.U8() == 2 && r.U8() == 2 && r.F32() == 750.0f);
    r.U8(); r.U8(); r.F32();
    CHECK(r.pos == n);

    // Two entries per page
    n = describe::WriteValues(&pair, 9, 4, buf, 6 + 2 * 6 + 3);
    CHECK(n == 6 + 2 * 6 && buf[5] == 2);
    CHECK((buf[3] | (buf[4] << 8)) == 4);
    CHECK(buf[6] == 1 && buf[7] == 3);  // Fifth value: node 1, Tempo Mode
    CHECK(describe::WriteValues(&pair, 9, 10, buf, sizeof(buf)) == 0);
}

void TestPresets() {
    PresetBank bank;
    CHECK(!bank.IsOccupied(0));
    uint8_t ids[] = {2, 0, 9};
    float values[] = {900.0f, 0.25f, 1.0f};
    bank.Save(3, "a_very_long_effect_key_indeed", 4, "A preset name longer than allowed", ids, values, 3);
    const PresetData& p = bank.Get(3);
    CHECK(p.occupied);
    CHECK(std::strlen(p.effectKey) == PRESET_KEY_LEN - 1);
    CHECK(std::strlen(p.name) == PRESET_NAME_LEN - 1);
    CHECK(p.schemaVersion == 4);
    CHECK(p.paramCount == 3);
    CHECK(p.params[1].id == 0 && p.params[1].value == 0.25f);

    Leaf leaf;
    leaf.Init(48000.0f);
    leaf.GetParameter(1)->SetValue(6.0f);   // Not in the preset: back to its default
    leaf.GetParameter(3)->SetValue(1.0f);
    ApplyPresetValues(p, &leaf);
    CHECK(leaf.GetParameter(0)->GetValue() == 0.25f);
    CHECK(leaf.GetParameter(1)->GetValue() == 3.0f);
    CHECK(leaf.GetParameter(2)->GetValue() == 900.0f);
    CHECK(leaf.GetParameter(3)->GetValue() == 0.0f);

    bank.ClearSlot(3);
    CHECK(!bank.IsOccupied(3));
    CHECK(bank.Get(3).effectKey[0] == '\0' && bank.Get(3).paramCount == 0);

    // Too many values are truncated to the slot's capacity
    uint8_t manyIds[PRESET_MAX_PARAMS + 4];
    float manyValues[PRESET_MAX_PARAMS + 4];
    for (size_t i = 0; i < PRESET_MAX_PARAMS + 4; ++i) {
        manyIds[i] = static_cast<uint8_t>(i);
        manyValues[i] = static_cast<float>(i);
    }
    bank.Save(0, "leaf", 1, "Many", manyIds, manyValues, PRESET_MAX_PARAMS + 4);
    CHECK(bank.Get(0).paramCount == PRESET_MAX_PARAMS);
}

} // namespace

int main() {
    TestPlainNames();
    TestIds();
    TestEffectList();
    TestDescription();
    TestDescriptionPaging();
    TestChain();
    TestValues();
    TestPresets();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
