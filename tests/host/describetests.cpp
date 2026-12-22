// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
//
// Host tests for stable parameter IDs, the effect description serialiser
// and effect type descriptions (core/describe). tests/host/stubs stands in for
// libDaisy. Build and run on a PC, for example:
//   g++ -std=c++20 -I. -Itests/host/stubs tests/host/describetests.cpp core/describe/description.cpp effects/effect.cpp effects/compoundeffect.cpp parameters/*.cpp core/link/cobs.cpp core/link/crc16.cpp core/link/link.cpp core/link/log.cpp -o describetests && ./describetests
// or with MSVC:
//   cl /std:c++20 /EHsc /I. /Itests\host\stubs tests\host\describetests.cpp core\describe\description.cpp effects\effect.cpp effects\compoundeffect.cpp parameters\effectparameter.cpp parameters\enumparameter.cpp parameters\integerparameter.cpp parameters\timeparameter.cpp parameters\valueparameter.cpp core\link\cobs.cpp core\link\crc16.cpp core\link\link.cpp core\link\log.cpp /Fe:describetests.exe && describetests.exe

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "controls.h"
#include "core/describe/description.h"
#include "core/link/protocol.h"
#include "ui/rowview.h"
#include "effects/compoundeffect.h"
#include "parameters/enumparameter.h"
#include "parameters/timeparameter.h"
#include "parameters/valueparameter.h"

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
        time->SetStepSize(1.0f);  // On no control: E2 steps it when editing
        AddParameter(2, time);

        auto* mode = new EnumParameter("Tempo Mode", {"Off", "On"}, 0, -1);
        AddParameter(3, mode);
        time->SetModeToggle(mode);
        if (expression) {
            auto* sweep = new ValueParameter("EP Sweep", 0.0f, 1.0f, 0.5f);
            sweep->BindPotentiometer(KNOB_EXP_IDX, PotCurve::REVERSE_LOG);
            AddParameter(4, sweep);
        }
    }
    bool expression = false;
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
    // Protocol version 13: an effect's parameters are on a knob or none
    CHECK(time.kind == 2 && time.toggle == 3 && time.step == 1.0f);
    CHECK(time.binding == 0 && time.control == describe::kNoIndex);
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

// Pages through a captured type's description (TYPE_DESCRIPTION) with
// buffers of size cap, checking each header
Paged DescribeTypeAll(const describe::TypeDescriptions& types, size_t type, const char* key, size_t cap) {
    Paged out;
    uint16_t start = 0;
    size_t keyLen = std::strlen(key);
    size_t header = 1 + keyLen + 5;
    do {
        Bytes page(cap);
        page.resize(types.WritePage(type, key, start, page.data(), cap));
        if (page.size() < header || page[0] != keyLen || std::memcmp(page.data() + 1, key, keyLen) != 0) {
            out.ok = false;
            break;
        }
        const uint8_t* h = page.data() + 1 + keyLen;
        uint16_t total = static_cast<uint16_t>(h[0] | (h[1] << 8));
        if (out.pages > 0 && total != out.total) { out.ok = false; break; }
        out.total = total;
        if ((h[2] | (h[3] << 8)) != start) { out.ok = false; break; }
        if (h[4] == 0 && start < total) { out.ok = false; break; }
        out.records.insert(out.records.end(), page.begin() + static_cast<long>(header), page.end());
        start = static_cast<uint16_t>(start + h[4]);
        out.pages++;
    } while (start < out.total && out.pages < 100);
    if (start != out.total) out.ok = false;
    return out;
}

void TestTypeDescriptions() {
    Bytes arena(4096);
    describe::TypeDescriptions types(arena.data(), arena.size());
    types.Reset(3);

    // A fresh instance: the same records as EFFECT_DESCRIPTION gives
    Leaf fresh;
    fresh.Init(48000.0f);
    Paged reference = DescribeAll(&fresh, link::kMaxPayload);
    CHECK(reference.ok);

    // Captured from an instance whose values have moved: each value is
    // still written as the default
    Leaf moved;
    moved.Init(48000.0f);
    moved.GetParameter(0)->SetValue(0.9f);
    moved.GetParameter(2)->SetValue(1200.0f);
    CHECK(!types.Captured(1));
    CHECK(types.Capture(1, &moved));
    CHECK(types.Captured(1));
    CHECK(!types.Captured(0) && !types.Captured(2) && !types.Captured(7));
    CHECK(types.Used() == reference.records.size());

    for (size_t cap : {150u, 200u, 300u, static_cast<unsigned>(link::kMaxPayload)}) {
        Paged paged = DescribeTypeAll(types, 1, "leaf", cap);
        CHECK(paged.ok);
        CHECK(paged.total == reference.total);
        CHECK(paged.records == reference.records);
    }

    Paged whole = DescribeTypeAll(types, 1, "leaf", link::kMaxPayload);
    Reader r{whole.records.data(), whole.records.size()};
    Parsed parsed;
    ParseRecords(r, whole.total, parsed);
    CHECK(parsed.ok);
    CHECK(parsed.nodes.size() == 1 && parsed.nodes[0].index == 0 && parsed.nodes[0].parent == 0xFF &&
          parsed.nodes[0].routing == describe::kRoutingNone && parsed.nodes[0].key == "leaf" &&
          parsed.nodes[0].name == "Leaf");
    CHECK(parsed.params.size() == 4);
    for (const ParamRec& p : parsed.params) {
        CHECK(p.node == 0);
        CHECK(p.value == p.def);
        CHECK((p.flags & describe::kParamDerived) == 0);
    }

    // Past the end and at the end; a type not captured; a buffer too small
    uint8_t buf[link::kMaxPayload];
    uint16_t total = whole.total;
    CHECK(types.WritePage(1, "leaf", total, buf, sizeof(buf)) == 1 + 4 + 5);
    CHECK(types.WritePage(1, "leaf", static_cast<uint16_t>(total + 1), buf, sizeof(buf)) == 0);
    CHECK(types.WritePage(0, "nope", 0, buf, sizeof(buf)) == 0);
    CHECK(types.WritePage(9, "nope", 0, buf, sizeof(buf)) == 0);
    CHECK(types.WritePage(1, "leaf", 0, buf, 12) == 0);

    // A compound captures every node, in pre-order
    Pair pair;
    pair.Init(48000.0f);
    CHECK(types.Capture(2, &pair));
    Paged pairPaged = DescribeTypeAll(types, 2, "pair", link::kMaxPayload);
    CHECK(pairPaged.ok && pairPaged.records == DescribeAll(&pair, link::kMaxPayload).records);
    // The first capture is untouched by the second
    CHECK(DescribeTypeAll(types, 1, "leaf", link::kMaxPayload).records == reference.records);

    // An arena too small: nothing captured, nothing used
    Bytes small(reference.records.size() - 1);
    describe::TypeDescriptions tight(small.data(), small.size());
    tight.Reset(1);
    CHECK(!tight.Capture(0, &fresh));
    CHECK(!tight.Captured(0) && tight.Used() == 0);
    CHECK(!tight.Capture(1, &fresh));  // Past Reset()'s count

    // Reset forgets every capture
    types.Reset(3);
    CHECK(!types.Captured(1) && types.Used() == 0);
}

// A parameter on the expression pedal is binding 4, control 0 (protocol
// version 13); knob indices stay below INFO's knob count
void TestExpressionBinding() {
    Leaf leaf;
    leaf.expression = true;
    leaf.Init(48000.0f);
    Paged all = DescribeAll(&leaf, link::kMaxPayload);
    CHECK(all.ok);
    Reader r{all.records.data(), all.records.size()};
    Parsed parsed;
    ParseRecords(r, all.total, parsed);
    CHECK(parsed.ok && parsed.params.size() == 5);
    if (parsed.params.size() != 5) return;
    CHECK(parsed.params[0].binding == 1 && parsed.params[0].control == 0);
    CHECK(parsed.params[4].id == 4 && parsed.params[4].binding == 4 && parsed.params[4].control == 0);
    CHECK(parsed.params[4].plain == "Sweep");
}

// An effect with more parameters than the display shows at a time: they
// take rows past row 7, which the display scrolls to (protocol version 17;
// before, they were hidden), up to the row limit
class Crowded : public Effect {
public:
    explicit Crowded(uint8_t autoCount = 10) : Effect("crowded", "Crowded"), autoCount_(autoCount) {}
    void Init(float sampleRate) override {
        sampleRate_ = sampleRate;
        for (uint8_t i = 0; i < autoCount_; i++) {
            auto* p = new ValueParameter("P", 0.0f, 1.0f, 0.5f);
            if (i < 2) p->BindPotentiometer(KNOB_3_IDX);  // Two on K3
            AddParameter(i, p);
        }
        AddParameter(200, new ValueParameter("Past", 0.0f, 1.0f, 0.5f, NUM_PARAMETER_ROWS));
        AddParameter(201, new ValueParameter("Row 3", 0.0f, 1.0f, 0.5f, 3));
    }
private:
    uint8_t autoCount_;
    void Process(const float* in, float* out, size_t size) override {
        std::memcpy(out, in, size * sizeof(float));
    }
    void Update() override {}
};

void TestDisplayRows() {
    Crowded e;
    e.Init(48000.0f);
    for (uint8_t i = 0; i < 10; i++) CHECK(e.FindParameterById(i)->GetDisplayIndex() == i);  // Rows 8 and 9 too
    CHECK(e.FindParameterById(200)->GetDisplayIndex() == -1);  // An explicit row at the limit is hidden
    CHECK(e.FindParameterById(201)->GetDisplayIndex() == 3);
    // Auto rows run out at the row limit
    Crowded full(NUM_PARAMETER_ROWS + 2);
    full.Init(48000.0f);
    CHECK(full.FindParameterById(NUM_PARAMETER_ROWS - 1)->GetDisplayIndex() == NUM_PARAMETER_ROWS - 1);
    CHECK(full.FindParameterById(NUM_PARAMETER_ROWS)->GetDisplayIndex() == -1);
    CHECK(full.FindParameterById(NUM_PARAMETER_ROWS + 1)->GetDisplayIndex() == -1);
    // EFFECT_DESCRIPTION reports rows below the limit, 255 for hidden
    Paged all = DescribeAll(&full, link::kMaxPayload);
    Reader r{all.records.data(), all.records.size()};
    Parsed parsed;
    ParseRecords(r, all.total, parsed);
    CHECK(parsed.ok);
    bool sawScrolled = false;
    for (const ParamRec& p : parsed.params) {
        CHECK(p.display < NUM_PARAMETER_ROWS || p.display == describe::kNoIndex);
        sawScrolled = sawScrolled || (p.display >= NUM_DISPLAY_ROWS && p.display != describe::kNoIndex);
    }
    CHECK(sawScrolled);
}

// Rows in an order of their own, gaps, two on one row and one hidden
class Sparse : public Effect {
public:
    Sparse() : Effect("sparse", "Sparse") {}
    void Init(float sampleRate) override {
        sampleRate_ = sampleRate;
        AddParameter(0, new ValueParameter("Row 5", 0.0f, 1.0f, 0.5f, 5));    // Index 0
        AddParameter(1, new ValueParameter("Row 0", 0.0f, 1.0f, 0.5f, 0));    // 1
        AddParameter(2, new ValueParameter("Row 12", 0.0f, 1.0f, 0.5f, 12));  // 2
        AddParameter(3, new ValueParameter("Hidden", 0.0f, 1.0f, 0.5f, -1));  // 3
        AddParameter(4, new ValueParameter("Also 5", 0.0f, 1.0f, 0.5f, 5));   // 4
        AddParameter(5, new ValueParameter("Row 31", 0.0f, 1.0f, 0.5f, NUM_PARAMETER_ROWS - 1));  // 5
    }
    void Process(const float* in, float* out, size_t size) override {
        std::memcpy(out, in, size * sizeof(float));
    }
    void Update() override {}
};

// The display's view (protocol version 17): E1 in row order, the view
// following it, the scroll bar
void TestRowView() {
    using namespace rowview;
    Sparse e;
    e.Init(48000.0f);
    CHECK(RowOf(&e, 3) == -1 && RowOf(&e, 5) == NUM_PARAMETER_ROWS - 1);
    // A new sound selects the lowest row
    CHECK(FirstInRowOrder(&e) == 1);
    CHECK(FirstInRowOrder(static_cast<Effect*>(nullptr)) == -1);
    // Forward: row 0, 5 (index 0, then 4), 12, 31, wrapping to row 0
    CHECK(AdjacentInRowOrder(&e, 1, 1) == 0);
    CHECK(AdjacentInRowOrder(&e, 0, 1) == 4);
    CHECK(AdjacentInRowOrder(&e, 4, 1) == 2);
    CHECK(AdjacentInRowOrder(&e, 2, 1) == 5);
    CHECK(AdjacentInRowOrder(&e, 5, 1) == 1);
    // Back, wrapping to row 31
    CHECK(AdjacentInRowOrder(&e, 1, -1) == 5);
    CHECK(AdjacentInRowOrder(&e, 5, -1) == 2);
    CHECK(AdjacentInRowOrder(&e, 4, -1) == 0);
    CHECK(AdjacentInRowOrder(&e, 0, -1) == 1);
    // From nothing selected, or a hidden one: the first, or the last going back
    CHECK(AdjacentInRowOrder(&e, -1, 1) == 1 && AdjacentInRowOrder(&e, 3, 1) == 1);
    CHECK(AdjacentInRowOrder(&e, -1, -1) == 5);
    CHECK(RowsUsed(&e) == NUM_PARAMETER_ROWS && RowsUsed(static_cast<Effect*>(nullptr)) == 0);

    // The view moves just far enough: the row at the top moving up, at the
    // bottom moving down
    CHECK(FirstRowToShow(0, 7, 8) == 0);
    CHECK(FirstRowToShow(0, 12, 8) == 5);
    CHECK(FirstRowToShow(5, 6, 8) == 5);
    CHECK(FirstRowToShow(5, 0, 8) == 0);
    CHECK(FirstRowToShow(5, 4, 8) == 4);
    CHECK(FirstRowToShow(0, 31, 8) == 24);
    CHECK(FirstRowToShow(24, 0, 8) == 0);  // Wrapping back to the top
    CHECK(FirstRowToShow(3, -1, 8) == 3);

    // The scroll bar: only with rows past the view
    ScrollBar bar = ScrollBarFor(0, 8, 8, 256, 8);
    CHECK(!bar.shown);
    bar = ScrollBarFor(0, 8, 32, 256, 8);
    CHECK(bar.shown && bar.top == 0 && bar.height == 64);
    bar = ScrollBarFor(24, 8, 32, 256, 8);
    CHECK(bar.shown && bar.top == 192 && bar.top + bar.height == 256);  // At the bottom
    bar = ScrollBarFor(12, 8, 32, 256, 8);
    CHECK(bar.top == 96);
    bar = ScrollBarFor(0, 8, 10, 256, 8);
    CHECK(bar.shown && bar.height == 204);
    bar = ScrollBarFor(0, 8, 400, 256, 8);
    CHECK(bar.height == 8);  // Never thinner than the minimum
}

// STATE (protocol version 13): the selected row, the editing flag and the
// knobs waiting for pickup; any change changes the bytes, which is what
// sends a subscribed app a STATE notification
void TestState() {
    describe::State s;
    s.mode = 0; s.effect = 3; s.sound = 5; s.soundCount = 12;
    s.flags = describe::kStateBypassed | describe::kStateEditing;
    s.selectedRow = 2;
    s.pickup = 0x05;
    s.firstRow = 9;
    s.functions = describe::kFunctionClick | describe::kFunctionPedalIn;
    uint8_t out[describe::kStateSize];
    describe::WriteState(s, out);
    // Version 17: the first row; version 21: the functions, last
    const uint8_t expected[] = {0, 3, 5, 0x21, 12, 2, 0x05, 9, 0x03};
    CHECK(describe::kStateSize == 9 && std::memcmp(out, expected, sizeof(expected)) == 0);
    describe::State none;
    describe::WriteState(none, out);
    CHECK(out[1] == describe::kNoIndex && out[5] == describe::kNoIndex && out[6] == 0 && out[7] == 0 && out[8] == 0);
    // Version 15: flag bit 6, the sound menu is open (selected row 255 then)
    describe::State menu;
    menu.flags = describe::kStateMenu;
    describe::WriteState(menu, out);
    CHECK(describe::kStateMenu == 0x40 && out[3] == 0x40 && out[5] == describe::kNoIndex);

    // Each new field alone changes the bytes
    uint8_t before[describe::kStateSize], after[describe::kStateSize];
    describe::WriteState(s, before);
    for (int field = 0; field < 6; field++) {
        describe::State t = s;
        if (field == 0) t.selectedRow = 3;
        if (field == 1) t.flags &= static_cast<uint8_t>(~describe::kStateEditing);
        if (field == 2) t.pickup = 0x04;
        if (field == 3) t.flags |= describe::kStateMenu;  // The menu opening notifies
        if (field == 4) t.firstRow = 10;                   // The view scrolling notifies
        if (field == 5) t.functions = describe::kFunctionClick;  // The pedal unplugged notifies
        describe::WriteState(t, after);
        CHECK(std::memcmp(before, after, describe::kStateSize) != 0);
    }

    // The selected row is the parameter's display row; none when hidden
    Crowded e;
    e.Init(48000.0f);
    CHECK(describe::SelectedRow(&e, 0) == 0);
    CHECK(describe::SelectedRow(&e, 7) == 7);
    CHECK(describe::SelectedRow(&e, 9) == 9);                    // Past the view: scrolled to
    CHECK(describe::SelectedRow(&e, 10) == describe::kNoIndex);  // Hidden
    CHECK(describe::SelectedRow(&e, 11) == 3);
    CHECK(describe::SelectedRow(&e, -1) == describe::kNoIndex);
    CHECK(describe::SelectedRow(&e, 99) == describe::kNoIndex);
    CHECK(describe::SelectedRow(nullptr, 0) == describe::kNoIndex);

    // Pickup: K3 waits while either parameter on it does
    KnobPickups pickups;
    CHECK(describe::KnobsWaiting(&e, pickups) == 0x04);  // Nothing seen yet: armed
    EffectParameter* a = e.FindParameterById(0);
    EffectParameter* b = e.FindParameterById(1);
    CHECK(pickups.Offer(a, 0.5f, 0.5f, 0.01f));
    CHECK(describe::KnobsWaiting(&e, pickups) == 0x04);  // b still waits
    CHECK(pickups.Offer(b, 0.5f, 0.5f, 0.01f));
    CHECK(describe::KnobsWaiting(&e, pickups) == 0);
    pickups.Arm(b);                                      // The app set b
    CHECK(describe::KnobsWaiting(&e, pickups) == 0x04);
    pickups.ArmAll();
    CHECK(describe::KnobsWaiting(&e, pickups) == 0x04);
    CHECK(describe::KnobsWaiting(nullptr, pickups) == 0);

    // The leaf's mix is on K1; its time parameter on no knob adds nothing,
    // and the expression pedal has no pickup
    Leaf leaf;
    leaf.expression = true;
    leaf.Init(48000.0f);
    CHECK(describe::KnobsWaiting(&leaf, pickups) == 0x01);
}

// INFO's role knobs (protocol version 14): mix K1, depth K2, rate K3,
// feedback K4, subdivision K5, in the protocol's role order
void TestRoleKnobs() {
    uint8_t knobs[8];
    std::memset(knobs, 0xAA, sizeof(knobs));
    CHECK(describe::RoleKnobs(knobs, sizeof(knobs)) == 5);
    const uint8_t expected[] = {0, 1, 2, 3, 4};
    CHECK(std::memcmp(knobs, expected, sizeof(expected)) == 0);
    CHECK(knobs[5] == 0xAA);  // Nothing past the roles
    CHECK(knobs[describe::MacroCode(MacroRole::FEEDBACK) - 1] == MACRO_KNOB_FEEDBACK_IDX);
    CHECK(describe::MacroCode(MacroRole::MIX) == 1 && describe::MacroCode(MacroRole::SUBDIVISION) == 5);
    std::memset(knobs, 0xAA, sizeof(knobs));
    CHECK(describe::RoleKnobs(knobs, 2) == 2 && knobs[0] == 0 && knobs[1] == 1 && knobs[2] == 0xAA);
}

// SETTINGS can describe encoder and push bindings; a push is numbered by its
// encoder. No setting has used one since protocol version 19
void TestSettingsBindings() {
    auto* tuning = new ValueParameter("E1 Tuner Ref", 420.0f, 460.0f, 440.0f, 2);
    tuning->BindEncoder(ENCODER_1_IDX, 0.5f);
    auto* bypass = new EnumParameter("E2 Bypass", {"Pass", "True"}, 0, 3);
    bypass->BindEncoder(ENCODER_2_IDX);
    auto* startOn = new EnumParameter("E2 Btn Start", {"First", "Last"}, 0, 4);
    startOn->BindButton(ENCODER_2_BUTTON_IDX);
    auto* other = new EnumParameter("E1 Btn", {"A", "B"}, 0, 5);
    other->BindButton(ENCODER_1_BUTTON_IDX);
    auto* level = new ValueParameter("K1 Met Vol", 0.0f, 1.0f, 0.7f, 0);
    level->BindPotentiometer(KNOB_1_IDX);
    std::vector<EffectParameter*> list = {tuning, bypass, startOn, other, level};
    for (size_t i = 0; i < list.size(); i++) list[i]->SetId(static_cast<uint8_t>(i));

    uint8_t page[link::kMaxPayload];
    size_t n = describe::WriteSettings(list, 0, page, sizeof(page));
    CHECK(n > 3 && page[0] == 5 && page[2] == 5);
    Reader r{page + 3, n > 3 ? n - 3 : 0};
    Parsed parsed;
    ParseRecords(r, 5, parsed);
    CHECK(parsed.ok && parsed.params.size() == 5);
    if (parsed.params.size() == 5) {
        CHECK(parsed.params[0].binding == 2 && parsed.params[0].control == 0 && parsed.params[0].step == 0.5f);
        CHECK(parsed.params[1].binding == 2 && parsed.params[1].control == 1);
        CHECK(parsed.params[2].binding == 3 && parsed.params[2].control == 1);  // E2's push
        CHECK(parsed.params[2].plain == "Btn Start" && parsed.params[2].name == "E2 Btn Start");
        CHECK(parsed.params[3].binding == 3 && parsed.params[3].control == 0);
        CHECK(parsed.params[4].binding == 1 && parsed.params[4].control == 0);
    }
    // Checked on the pedal (2026-12-11): button 4 is E1's push, button 5 E2's,
    // in the order Hardware::InitControls() adds them
    CHECK(ENCODER_1_BUTTON_IDX == NUM_SWITCHES && ENCODER_2_BUTTON_IDX == NUM_SWITCHES + 1);
    CHECK(EncoderForButton(4) == 0 && EncoderForButton(5) == 1);
    CHECK(EncoderForButton(ENCODER_1_BUTTON_IDX) == ENCODER_1_IDX);
    CHECK(EncoderForButton(ENCODER_2_BUTTON_IDX) == ENCODER_2_IDX);
    CHECK(EncoderForButton(SWITCH_1_IDX) == -1);
    for (EffectParameter* p : list) delete p;
}

} // namespace

// SET_FUNCTION's rules and TUNER's bytes (protocol version 21)
void TestFunctions() {
    using describe::Function;
    using describe::FunctionAllowed;
    describe::State s;  // Playing a valid sound, nothing plugged in
    for (bool on : {false, true}) {
        CHECK(FunctionAllowed(s, Function::Tuner, on));
        CHECK(FunctionAllowed(s, Function::Metronome, on));
        CHECK(FunctionAllowed(s, Function::Volume, on) == !on);
    }
    s.functions = describe::kFunctionPedalIn;
    CHECK(FunctionAllowed(s, Function::Volume, true));
    s.functions |= describe::kFunctionPedalUsed;
    CHECK(!FunctionAllowed(s, Function::Volume, true));

    s.functions = describe::kFunctionPedalIn;
    s.flags = describe::kStateMenu;  // Only the tuner waits for the menu
    CHECK(!FunctionAllowed(s, Function::Tuner, true) && FunctionAllowed(s, Function::Tuner, false));
    CHECK(FunctionAllowed(s, Function::Metronome, true) && FunctionAllowed(s, Function::Volume, true));

    s.flags = describe::kStateInvalid;  // Tuning needs no valid sound
    CHECK(FunctionAllowed(s, Function::Tuner, true));
    CHECK(!FunctionAllowed(s, Function::Metronome, true) && !FunctionAllowed(s, Function::Volume, true));
    s.flags |= describe::kStateVolume;
    s.functions = 0;  // Unplugged while on: already on, and can be turned off
    CHECK(FunctionAllowed(s, Function::Volume, true) && FunctionAllowed(s, Function::Volume, false));

    s.flags = 0;
    s.functions = describe::kFunctionPedalIn;
    s.mode = 2;  // The tuner: only the tuner answers
    CHECK(FunctionAllowed(s, Function::Tuner, true) && FunctionAllowed(s, Function::Tuner, false));
    CHECK(!FunctionAllowed(s, Function::Metronome, false) && !FunctionAllowed(s, Function::Volume, false));
    s.mode = 3;  // Settings: none
    for (uint8_t f = 0; f < describe::kFunctionCount; f++) {
        CHECK(!FunctionAllowed(s, static_cast<Function>(f), true) && !FunctionAllowed(s, static_cast<Function>(f), false));
    }

    describe::TunerReading r;
    r.note = 4;
    r.octave = -1;
    r.cents = -2.5f;
    r.frequency = 82.0f;
    r.reference = 441.0f;
    uint8_t out[describe::kTunerSize];
    describe::WriteTuner(r, out);
    const uint8_t expected[] = {4, 0xFF, 0, 0, 0x20, 0xC0, 0, 0, 0xA4, 0x42, 0, 0x80, 0xDC, 0x43};
    CHECK(sizeof(out) == 14 && std::memcmp(out, expected, sizeof(expected)) == 0);
    r.note = describe::kNoIndex;  // No note: only the reference
    describe::WriteTuner(r, out);
    const uint8_t none[] = {255, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x80, 0xDC, 0x43};
    CHECK(std::memcmp(out, none, sizeof(none)) == 0);
}

int main() {
    TestPlainNames();
    TestIds();
    TestEffectList();
    TestDescription();
    TestDescriptionPaging();
    TestChain();
    TestValues();
    TestTypeDescriptions();
    TestSettingsBindings();
    TestExpressionBinding();
    TestDisplayRows();
    TestRowView();
    TestState();
    TestFunctions();
    TestRoleKnobs();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
