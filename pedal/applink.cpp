// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#include "applink.h"

#include <cmath>
#include <cstring>

#include "../configlimits.h"
#include "../hardware.h"
#include "../sounds.h"
#include "../core/chain/chain.h"
#include "../core/config/cabir.h"
#include "../core/config/uploadmarker.h"
#include "../core/link/log.h"
#include "../core/link/pages.h"
#include "../effects/effect.h"
#include "../effects/effectfactory.h"
#include "../effects/innerparameters.h"
#include "../effects/primitivefactory.h"
#include "../parameters/enumparameter.h"
#include "cabirs.h"
#include "effectbuilder.h"
#include "pedalsettings.h"
#include "pedalstore.h"
#include "soundlist.h"
#include "uploadmarkerram.h"

namespace perspective {

namespace {

uint16_t ReadU16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0] | (p[1] << 8));
}

// The configuration record: the stored one the effects were built from
// (their chain entries point into it), what GET_CONFIGURATION reads, and
// what PUT_CONFIGURATION is sending
constexpr size_t kMaxConfigBytes = PedalStore::kMaxConfigBytes;
uint8_t DSY_SDRAM_BSS g_configReadBuffer[kMaxConfigBytes];
uint8_t DSY_SDRAM_BSS g_configUploadBuffer[kMaxConfigBytes];
link::PagedUpload g_configUpload(g_configUploadBuffer, kMaxConfigBytes);

// The list as GET_SOUNDS reads it, encoded once per list version, and the
// list PUT_SOUNDS is sending
uint8_t DSY_SDRAM_BSS g_soundReadBuffer[config::kMaxSoundListBytes + 256];
uint8_t DSY_SDRAM_BSS g_soundUploadBuffer[config::kMaxSoundListBytes + 256];
link::PagedUpload g_soundUpload(g_soundUploadBuffer, config::kMaxSoundListBytes);

// The cab impulse response PUT_CAB_IR is sending, and the slot it is for
uint8_t DSY_SDRAM_BSS g_cabIrUploadBuffer[config::kCabIrMaxBytes];
link::PagedUpload g_cabIrUpload(g_cabIrUploadBuffer, config::kCabIrMaxBytes);
uint8_t g_cabIrUploadSlot = 0;

} // namespace

AppLink::AppLink(Hardware& hardware, PedalControl& pedal, PedalStore& store, EffectBuilder& builder,
                 SoundList& sounds, PedalSettings& settings, CabIrs& cabIrs)
    : hardware_(hardware), pedal_(pedal), store_(store), builder_(builder), soundList_(sounds),
      settings_(settings), cabIrs_(cabIrs), effects_(builder.Effects()) {}

describe::State AppLink::ReadState() const {
    describe::State s;
    Effect* current = pedal_.CurrentEffect();
    if (pedal_.Bypassed()) s.flags |= describe::kStateBypassed;
    if (!current) s.flags |= describe::kStateInvalid;
    if (pedal_.MetronomeOn()) s.flags |= describe::kStateMetronome;
    if (pedal_.VolumeMode()) s.flags |= describe::kStateVolume;
    if (soundList_.Edited()) s.flags |= describe::kStateEdited;
    if (soundList_.MenuOpen()) s.flags |= describe::kStateMenu;
    s.selectedRow = pedal_.SelectedRow();
    if (s.selectedRow != describe::kNoIndex && pedal_.EditingSelected()) s.flags |= describe::kStateEditing;
    s.mode = pedal_.ModeCode();
    s.effect = current && pedal_.CurrentEffectIndex() < 0xFF
        ? static_cast<uint8_t>(pedal_.CurrentEffectIndex()) : describe::kNoIndex;
    s.sound = static_cast<uint8_t>(soundList_.Current());
    s.soundCount = static_cast<uint8_t>(soundList_.Count());
    s.pickup = pedal_.KnobsWaiting();
    s.firstRow = pedal_.FirstRow();
    if (current && current->MakesClick()) s.functions |= describe::kFunctionClick;
    if (pedal_.ExpressionPedalIn()) s.functions |= describe::kFunctionPedalIn;
    if (current && current->UsesExpressionPedal()) s.functions |= describe::kFunctionPedalUsed;
    return s;
}

void AppLink::WriteState(uint8_t* out) const { describe::WriteState(ReadState(), out); }

void AppLink::ServiceTuner(link::Link& link, uint32_t now) {
    if (!pedal_.InTuner()) {
        tunerSent_ = false;
        return;
    }
    if (tunerSent_ && now - lastTunerMs_ < kTunerIntervalMs) return;
    uint8_t reading[describe::kTunerSize];
    describe::WriteTuner(pedal_.ReadTuner(), reading);
    if (tunerSent_ && std::memcmp(reading, lastTuner_, sizeof(reading)) == 0) return;
    if (!link.Send(link::MessageType::Tuner, 0, reading, sizeof(reading))) return;
    std::memcpy(lastTuner_, reading, sizeof(reading));
    tunerSent_ = true;
    lastTunerMs_ = now;
}

// Replies STATE, which also counts as notifying the change
void AppLink::ReplyState(link::Link& link, uint8_t seq) {
    WriteState(lastState_);
    link.Send(link::MessageType::State, seq, lastState_, kStateSize);
}

// Sends the app what changed since the last call, at most every
// kSyncIntervalMs, once it has subscribed: STATE when any of its bytes
// change (mode, effect, sound, flags, selection, pickup), and VALUES_CHANGED for parameter values.
void AppLink::Service() {
    link::Link& link = hardware_.GetLink();
    if (!link.IsConnected()) {
        subscribed_ = false;
        return;
    }
    if (!subscribed_) return;

    uint32_t now = System::GetNow();
    if (now - lastSyncMs_ < kSyncIntervalMs) return;
    lastSyncMs_ = now;

    // Settings changed on the pedal, in its menu; again next time if the
    // link has no room
    if (settings_.Changed() && SendSettings(link, 0)) settings_.ClearChanged();

    uint8_t state[kStateSize];
    WriteState(state);
    if (std::memcmp(state, lastState_, kStateSize) != 0
        && link.Send(link::MessageType::State, 0, state, kStateSize)) {
        std::memcpy(lastState_, state, kStateSize);
    }
    ServiceTuner(link, now);

    // A different effect: the app reads its values after the STATE change
    Effect* current = pedal_.CurrentEffect();
    if (valueTracker_.GetEffect() != current) {
        valueTracker_.Reset(current);
        return;
    }
    static uint8_t buf[link::kMaxPayload];
    size_t len = valueTracker_.WriteChanges(static_cast<uint8_t>(pedal_.CurrentEffectIndex()), buf, sizeof(buf));
    if (len > 0 && link.Send(link::MessageType::ValuesChanged, 0, buf, len)) {
        valueTracker_.Commit();
    }
}

bool AppLink::HandleSetParameter(link::Link& link, uint8_t seq, const uint8_t* payload, size_t len) {
    constexpr uint8_t type = static_cast<uint8_t>(link::MessageType::SetParameter);
    if (len != 7 || payload[0] >= effects_.size()) {
        return link.SendError(link::ErrorCode::BadPayload, type, seq);
    }
    // Only the current effect, while the pedal is showing it
    Effect* current = pedal_.CurrentEffect();
    if (!pedal_.Playing() || soundList_.MenuOpen() || !current || payload[0] != pedal_.CurrentEffectIndex()) {
        return link.SendError(link::ErrorCode::BadState, type, seq);
    }
    EffectParameter* param = describe::FindParameter(current, payload[1], payload[2]);
    float value;
    std::memcpy(&value, payload + 3, sizeof(value));
    if (!param || param->IsInternal() || !std::isfinite(value)) {
        return link.SendError(link::ErrorCode::BadPayload, type, seq);
    }
    // Inside a chain, what the chain sets (a fixed value, a mapping, tap
    // tempo) would overwrite an edit or be overwritten by the chain
    const bool inner = payload[1] != 0;
    if (inner && !IsEditableInner(param)) {
        return link.SendError(link::ErrorCode::NotSupported, type, seq);
    }

    switch (param->GetKind()) {
        case ParameterKind::ENUM:
            static_cast<EnumParameter*>(param)->SetSelectedIndex(static_cast<int>(std::lround(value)));
            break;
        case ParameterKind::INTEGER:
            param->SetValue(std::round(value));
            break;
        default:
            param->SetValue(value);
            break;
    }
    pedal_.OnAppEdit(param, inner);
    valueTracker_.Note(param);

    // Reply with the value applied, after clamping and rounding
    uint8_t reply[8];
    float applied = param->GetValue();
    reply[0] = payload[0];
    reply[1] = 1;
    reply[2] = payload[1];
    reply[3] = param->GetId();
    std::memcpy(reply + 4, &applied, sizeof(applied));
    return link.Send(link::MessageType::ValuesChanged, seq, reply, sizeof(reply));
}

bool AppLink::HandleMessage(link::Link& link, link::MessageType type, uint8_t seq,
                                const uint8_t* payload, size_t len) {
    using link::MessageType;
    static uint8_t reply[link::kMaxPayload];
    size_t replyLen = 0;
    MessageType replyType = MessageType::Ack;

    switch (type) {
        case MessageType::GetState: {
            if (len != 0) break;
            WriteState(reply);
            replyLen = kStateSize;
            replyType = MessageType::State;
            break;
        }
        case MessageType::ListEffects:
            if (len != 1) break;
            replyLen = describe::WriteEffectList(effects_, payload[0], reply, sizeof(reply));
            replyType = MessageType::EffectList;
            break;
        case MessageType::DescribeEffect:
        case MessageType::GetValues:
        case MessageType::GetChain: {
            if (len != 3 || payload[0] >= effects_.size()) break;
            Effect* effect = effects_[payload[0]];
            uint16_t start = ReadU16(payload + 1);
            if (type == MessageType::GetChain) {
                if (!describe::IsChain(effect)) {
                    link.SendError(link::ErrorCode::NotSupported, static_cast<uint8_t>(type), seq);
                    return true;
                }
                replyLen = describe::WriteChain(effect, payload[0], start, reply, sizeof(reply));
                replyType = MessageType::Chain;
            } else if (type == MessageType::DescribeEffect) {
                replyLen = describe::WriteDescription(effect, payload[0], start, reply, sizeof(reply));
                replyType = MessageType::EffectDescription;
            } else {
                replyLen = describe::WriteValues(effect, payload[0], start, reply, sizeof(reply));
                replyType = MessageType::Values;
            }
            break;
        }
        case MessageType::SetParameter:
            HandleSetParameter(link, seq, payload, len);
            return true;
        case MessageType::GetSounds:
            HandleGetSounds(link, seq, payload, len);
            return true;
        case MessageType::PutSounds:
            HandlePutSounds(link, seq, payload, len);
            return true;
        case MessageType::SaveSound:
            HandleSaveSound(link, seq, len);
            return true;
        case MessageType::GetConfiguration:
            HandleGetConfiguration(link, seq, payload, len);
            return true;
        case MessageType::GetLimits:
            HandleGetLimits(link, seq, len);
            return true;
        case MessageType::GetCosts:
            HandleGetCosts(link, seq, payload, len);
            return true;
        case MessageType::GetSettings:
            HandleGetSettings(link, seq, payload, len);
            return true;
        case MessageType::DescribeType:
            HandleDescribeType(link, seq, payload, len);
            return true;
        case MessageType::SetSetting:
            HandleSetSetting(link, seq, payload, len);
            return true;
        case MessageType::PutConfiguration:
            HandlePutConfiguration(link, seq, payload, len);
            return true;
        case MessageType::RestoreDefaults:
            HandleRestoreDefaults(link, seq, len);
            return true;
        case MessageType::GetCabIrs:
            HandleGetCabIrs(link, seq, len);
            return true;
        case MessageType::PutCabIr:
            HandlePutCabIr(link, seq, payload, len);
            return true;
        case MessageType::DeleteCabIr:
            HandleDeleteCabIr(link, seq, payload, len);
            return true;
        case MessageType::SelectSound: {
            if (len != 1 || payload[0] >= soundList_.Count()) break;
            if (!pedal_.Playing() || soundList_.MenuOpen()) {
                link.SendError(link::ErrorCode::BadState, static_cast<uint8_t>(type), seq);
                return true;
            }
            pedal_.SelectSound(payload[0]);
            ReplyState(link, seq);
            return true;
        }
        case MessageType::SelectEffect: {
            // Kept from before sounds: the first valid sound on that chain
            if (len != 1 || payload[0] >= effects_.size()) break;
            int found = -1;
            const std::vector<config::Sound>& sounds = soundList_.Sounds();
            for (size_t i = 0; i < sounds.size() && found < 0; i++) {
                if (FindChainForSound(sounds[i], effects_) == payload[0] && SoundIsPlayable(sounds[i], effects_)) {
                    found = static_cast<int>(i);
                }
            }
            if (!pedal_.Playing() || soundList_.MenuOpen() || found < 0) {
                link.SendError(link::ErrorCode::BadState, static_cast<uint8_t>(type), seq);
                return true;
            }
            if (pedal_.CurrentEffect() != effects_[payload[0]]) pedal_.SelectSound(static_cast<size_t>(found));
            ReplyState(link, seq);
            return true;
        }
        case MessageType::SetBypass: {
            if (len != 1 || payload[0] > 1) break;
            if (!pedal_.Playing()) {
                link.SendError(link::ErrorCode::BadState, static_cast<uint8_t>(type), seq);
                return true;
            }
            pedal_.SetBypass(payload[0] != 0);
            ReplyState(link, seq);
            return true;
        }
        case MessageType::SetFunction: {
            if (len != 2 || payload[0] >= describe::kFunctionCount || payload[1] > 1) break;
            const auto function = static_cast<describe::Function>(payload[0]);
            const bool on = payload[1] != 0;
            if (!describe::FunctionAllowed(ReadState(), function, on)) {
                link.SendError(link::ErrorCode::BadState, static_cast<uint8_t>(type), seq);
                return true;
            }
            pedal_.SetFunction(function, on);
            ReplyState(link, seq);
            return true;
        }
        case MessageType::Subscribe: {
            if (len != 1 || payload[0] > 1) break;
            subscribed_ = payload[0] != 0;
            valueTracker_.Reset(subscribed_ ? pedal_.CurrentEffect() : nullptr);
            tunerSent_ = false;
            ReplyState(link, seq);
            return true;
        }
        default:
            return false;
    }

    if (replyLen == 0) {
        link.SendError(link::ErrorCode::BadPayload, static_cast<uint8_t>(type), seq);
    } else {
        link.Send(replyType, seq, reply, replyLen);
    }
    return true;
}

// ---------------------------------------------------------------------------
// Sounds in the control app (protocol version 6)

void AppLink::HandleGetSounds(link::Link& link, uint8_t seq, const uint8_t* payload, size_t len) {
    constexpr uint8_t type = static_cast<uint8_t>(link::MessageType::GetSounds);
    if (len != 2) {
        link.SendError(link::ErrorCode::BadPayload, type, seq);
        return;
    }
    if (soundReadVersion_ != soundList_.Version()) {
        soundReadSize_ = config::EncodeSoundList(soundList_.Sounds(), g_soundReadBuffer, sizeof(g_soundReadBuffer));
        soundReadVersion_ = soundList_.Version();
    }
    static uint8_t reply[link::kMaxPayload];
    size_t n = WriteSoundsPage(g_soundReadBuffer, soundReadSize_, soundList_.Version(), ReadU16(payload),
                               reply, sizeof(reply));
    if (n == 0) {
        link.SendError(link::ErrorCode::BadPayload, type, seq);
        return;
    }
    link.Send(link::MessageType::Sounds, seq, reply, n);
}

void AppLink::HandlePutSounds(link::Link& link, uint8_t seq, const uint8_t* payload, size_t len) {
    constexpr uint8_t type = static_cast<uint8_t>(link::MessageType::PutSounds);
    // Each page names the list version it replaces (protocol version 15)
    link::PagedUpload::Result result = g_soundUpload.AcceptVersioned(soundList_.Version(), payload, len);
    if (result == link::PagedUpload::Result::Changed) {
        logging::Warn("Sounds: upload refused, the list changed since it was read");
        link.SendError(link::ErrorCode::Changed, type, seq);
        return;
    }
    if (result == link::PagedUpload::Result::Bad) {
        link.SendError(link::ErrorCode::BadPayload, type, seq);
        return;
    }
    if (result == link::PagedUpload::Result::More) {
        link.Send(link::MessageType::Ack, seq, nullptr, 0);
        return;
    }

    // The last page: check the whole list, store it, then use it
    static std::vector<config::Sound> incoming;
    config::Error error = config::DecodeSoundList(g_soundUpload.Data(), g_soundUpload.Size(), incoming);
    g_soundUpload.Reset();
    if (error != config::Error::None || FindUnfitSound(incoming, effects_) >= 0) {
        logging::Warn("Sounds: upload refused (%s)",
                      error != config::Error::None ? config::ErrorName(error) : "a sound does not fit its chain");
        link.SendError(link::ErrorCode::BadPayload, type, seq);
        return;
    }
    if (!pedal_.Playing() || soundList_.MenuOpen()) {
        link.SendError(link::ErrorCode::BadState, type, seq);
        return;
    }
    if (!soundList_.Replace(incoming)) {
        link.SendError(link::ErrorCode::StorageFailed, type, seq);
        return;
    }
    size_t count = soundList_.Count();
    pedal_.SelectSound(soundList_.Current() < count ? soundList_.Current() : count - 1);
    link.Send(link::MessageType::Ack, seq, nullptr, 0);
}

void AppLink::HandleSaveSound(link::Link& link, uint8_t seq, size_t len) {
    constexpr uint8_t type = static_cast<uint8_t>(link::MessageType::SaveSound);
    if (len != 0) {
        link.SendError(link::ErrorCode::BadPayload, type, seq);
        return;
    }
    Effect* current = pedal_.CurrentEffect();
    if (!pedal_.Playing() || soundList_.MenuOpen() || !current || soundList_.Current() >= soundList_.Count()) {
        link.SendError(link::ErrorCode::BadState, type, seq);
        return;
    }
    // As the menu's Save, but written before replying
    bool wasEdited = false;
    if (!soundList_.SaveCurrent(current, wasEdited)) {
        link.SendError(link::ErrorCode::StorageFailed, type, seq);
        return;
    }
    if (wasEdited && pedal_.Playing()) soundList_.ShowTitle();
    link.Send(link::MessageType::Ack, seq, nullptr, 0);
}

// ---------------------------------------------------------------------------
// The configuration in the control app (protocol version 7)

void AppLink::HandleGetConfiguration(link::Link& link, uint8_t seq, const uint8_t* payload, size_t len) {
    constexpr uint8_t type = static_cast<uint8_t>(link::MessageType::GetConfiguration);
    if (len != 2) {
        link.SendError(link::ErrorCode::BadPayload, type, seq);
        return;
    }
    // The running configuration with the pedal's sounds, encoded once for
    // each version of the sound list. A sound on a chain not in the
    // configuration cannot be part of one, so it is left out.
    const std::vector<config::Sound>& sounds = soundList_.Sounds();
    if (configReadSize_ == 0 || configReadVersion_ != soundList_.Version()) {
        static config::Configuration copy;
        const config::Configuration& running = builder_.Configuration();
        copy = running;
        copy.sounds.clear();
        for (const config::Sound& sound : sounds) {
            if (running.FindChain(sound.chain) >= 0) copy.sounds.push_back(sound);
        }
        configReadSize_ = config::Encode(copy, g_configReadBuffer, sizeof(g_configReadBuffer));
        configReadVersion_ = soundList_.Version();
        if (copy.sounds.size() != sounds.size()) {
            logging::Warn("Configuration: %u sounds on chains it does not have are left out",
                          static_cast<unsigned>(sounds.size() - copy.sounds.size()));
        }
    }
    if (configReadSize_ == 0) {
        link.SendError(link::ErrorCode::NotSupported, type, seq);  // Too large to encode
        return;
    }
    static uint8_t reply[link::kMaxPayload];
    const uint8_t header[] = {static_cast<uint8_t>(builder_.GetSource())};
    size_t n = link::WritePage(header, sizeof(header), g_configReadBuffer, configReadSize_, ReadU16(payload),
                               reply, sizeof(reply));
    if (n == 0) {
        link.SendError(link::ErrorCode::BadPayload, type, seq);
        return;
    }
    link.Send(link::MessageType::Configuration, seq, reply, n);
}

void AppLink::HandlePutConfiguration(link::Link& link, uint8_t seq, const uint8_t* payload, size_t len) {
    constexpr uint8_t type = static_cast<uint8_t>(link::MessageType::PutConfiguration);
    // Each page names the sound list version its sounds replace, compared
    // once the record is complete (protocol version 16)
    link::PagedUpload::Result result = g_configUpload.AcceptKeepingVersion(payload, len);
    if (result == link::PagedUpload::Result::Bad) {
        link.SendError(link::ErrorCode::BadPayload, type, seq);
        return;
    }
    if (result == link::PagedUpload::Result::More) {
        link.Send(link::MessageType::Ack, seq, nullptr, 0);
        return;
    }

    // The last page: check what can be checked without building it
    static config::Configuration incoming;
    const uint8_t* record = g_configUpload.Data();
    size_t size = g_configUpload.Size();
    uint16_t listVersion = g_configUpload.PageVersion();
    g_configUpload.Reset();
    config::Error error = config::Decode(record, size, incoming);
    char why[64];
    if (error != config::Error::None) {
        logging::Warn("Configuration: upload refused, the record does not decode (%s)", config::ErrorName(error));
        link.SendError(link::ErrorCode::BadPayload, type, seq);
        return;
    }
    if (!ConfigurationFits(incoming, why, sizeof(why))) {
        logging::Warn("Configuration %s: upload refused, %s", incoming.name, why);
        link.SendError(link::ErrorCode::BadPayload, type, seq);
        return;
    }
    if (!pedal_.Playing() || soundList_.MenuOpen() || restartPending_) {
        link.SendError(link::ErrorCode::BadState, type, seq);
        return;
    }
    // Its sounds would replace a list changed since the app read it: nothing
    // is written, the configuration included
    if (ConfigurationReplacesChangedList(incoming, listVersion, soundList_.Version())) {
        logging::Warn("Configuration %s: upload refused, the sound list changed since it was read", incoming.name);
        link.SendError(link::ErrorCode::Changed, type, seq);
        return;
    }

    // Stored in the copy not in use, so the running one stays until the
    // restart, and is the one to fall back to if this cannot be built
    // Audio passes through dry from here until the restart
    pedal_.HoldDry(true);
    uint32_t sequence = 0;
    // Without sounds it leaves the list as it is, which the restart would
    // lose if the list is not stored (protocol version 22)
    if ((incoming.sounds.empty() && !soundList_.EnsureStored())
        || !store_.SaveConfiguration(record, size, false, &sequence)) {
        pedal_.HoldDry(false);
        logging::Error("Configuration %s: storing it failed", incoming.name);
        link.SendError(link::ErrorCode::StorageFailed, type, seq);
        return;
    }
    // The startup after the restart is the first for this copy: it leaves a
    // chain out at the refuse level (protocol version 18). Kept through the
    // reset, not a power cycle (pedal/uploadmarkerram.h)
    config::LeaveUploadMarker(UploadMarkerWords(), sequence);
    // Its sounds, if it has any, replace the pedal's
    if (!incoming.sounds.empty()) {
        if (!store_.SaveSounds(incoming.sounds, false)) {
            logging::Error("Configuration %s: storing its sounds failed; the previous sounds stay", incoming.name);
        }
    }
    soundList_.CancelPendingSave();  // Whatever the menu had queued is replaced
    logging::Info("Configuration %s: stored (%u bytes, %u chains, %u sounds); restarting", incoming.name,
                  static_cast<unsigned>(size), static_cast<unsigned>(incoming.chains.size()),
                  static_cast<unsigned>(incoming.sounds.size()));
    // Audio stays dry until the restart
    restartPending_ = true;
    restartRequestedMs_ = System::GetNow();
    link.Send(link::MessageType::Ack, seq, nullptr, 0);
}

void AppLink::HandleRestoreDefaults(link::Link& link, uint8_t seq, size_t len) {
    constexpr uint8_t type = static_cast<uint8_t>(link::MessageType::RestoreDefaults);
    if (len != 0) {
        link.SendError(link::ErrorCode::BadPayload, type, seq);
        return;
    }
    if (!pedal_.Playing() || soundList_.MenuOpen() || restartPending_) {
        link.SendError(link::ErrorCode::BadState, type, seq);
        return;
    }
    // Audio passes through dry from here until the restart
    pedal_.HoldDry(true);
    settings_.WriteHeld(soundList_.Current());  // The settings are kept
    // The sounds first: a power cut between the two leaves the stored
    // configuration with its own sounds, not sounds on missing chains
    const bool forgotten = soundList_.Forget();
    if (!forgotten || !store_.DeleteConfiguration()) {
        if (forgotten) soundList_.UndoForget();
        pedal_.HoldDry(false);
        logging::Error("Restoring the defaults failed: could not write to flash");
        link.SendError(link::ErrorCode::StorageFailed, type, seq);
        return;
    }
    logging::Info("Defaults restored: the stored sounds and configuration are deleted; restarting");
    restartPending_ = true;
    restartRequestedMs_ = System::GetNow();
    link.Send(link::MessageType::Ack, seq, nullptr, 0);
}

// ---------------------------------------------------------------------------
// Cab impulse responses (protocol version 23)

void AppLink::HandleGetCabIrs(link::Link& link, uint8_t seq, size_t len) {
    constexpr uint8_t type = static_cast<uint8_t>(link::MessageType::GetCabIrs);
    static uint8_t reply[link::kMaxPayload];
    static_assert(4 + CabIrs::kSlots * (3 + config::kCabIrNameLen - 1) <= sizeof(reply), "one message holds them");
    if (len != 0) {
        link.SendError(link::ErrorCode::BadPayload, type, seq);
        return;
    }
    size_t n = config::WriteCabIrs(cabIrs_.Slots(), static_cast<uint8_t>(CabIrs::kSlots), pedal_.CabPlaying(), reply,
                                   sizeof(reply));
    link.Send(link::MessageType::CabIrs, seq, reply, n);
}

void AppLink::HandlePutCabIr(link::Link& link, uint8_t seq, const uint8_t* payload, size_t len) {
    constexpr uint8_t type = static_cast<uint8_t>(link::MessageType::PutCabIr);
    // slot, start, total, bytes. A page for another slot than the record in
    // progress does not continue it
    link::PagedUpload::Result result = link::PagedUpload::Result::Bad;
    if (len > 5 && payload[0] < CabIrs::kSlots) {
        const uint16_t start = ReadU16(payload + 1);
        if (start == 0) g_cabIrUploadSlot = payload[0];
        if (payload[0] == g_cabIrUploadSlot) {
            result = g_cabIrUpload.Accept(start, ReadU16(payload + 3), payload + 5, len - 5);
        }
    }
    if (result == link::PagedUpload::Result::Bad) {
        g_cabIrUpload.Reset();
        link.SendError(link::ErrorCode::BadPayload, type, seq);
        return;
    }
    if (result == link::PagedUpload::Result::More) {
        link.Send(link::MessageType::Ack, seq, nullptr, 0);
        return;
    }

    // The last page. The buffer keeps the record until the next upload
    const size_t size = g_cabIrUpload.Size();
    g_cabIrUpload.Reset();
    config::CabIr ir;
    if (!config::DecodeCabIr(g_cabIrUploadBuffer, size, ir)) {
        logging::Warn("Cab IR %u: upload refused, the record is not a usable IR",
                      static_cast<unsigned>(g_cabIrUploadSlot + 1));
        link.SendError(link::ErrorCode::BadPayload, type, seq);
        return;
    }
    if (!pedal_.Playing() || soundList_.MenuOpen() || restartPending_) {
        link.SendError(link::ErrorCode::BadState, type, seq);
        return;
    }
    if (!cabIrs_.Put(g_cabIrUploadSlot, g_cabIrUploadBuffer, size, true)) {
        link.SendError(link::ErrorCode::StorageFailed, type, seq);
        return;
    }
    link.Send(link::MessageType::Ack, seq, nullptr, 0);
}

void AppLink::HandleDeleteCabIr(link::Link& link, uint8_t seq, const uint8_t* payload, size_t len) {
    constexpr uint8_t type = static_cast<uint8_t>(link::MessageType::DeleteCabIr);
    if (len != 1 || payload[0] >= CabIrs::kSlots) {
        link.SendError(link::ErrorCode::BadPayload, type, seq);
        return;
    }
    if (!pedal_.Playing() || soundList_.MenuOpen() || restartPending_) {
        link.SendError(link::ErrorCode::BadState, type, seq);
        return;
    }
    if (!cabIrs_.Delete(payload[0], true)) {
        link.SendError(link::ErrorCode::StorageFailed, type, seq);
        return;
    }
    link.Send(link::MessageType::Ack, seq, nullptr, 0);
}

// ---------------------------------------------------------------------------
// Limits and costs for the control app (protocol version 8)

void AppLink::HandleGetLimits(link::Link& link, uint8_t seq, size_t len) {
    if (len != 0) {
        link.SendError(link::ErrorCode::BadPayload, static_cast<uint8_t>(link::MessageType::GetLimits), seq);
        return;
    }
    limits::Limits l;
    float sampleRate = hardware_.AudioSampleRate();
    l.blockUs = sampleRate > 0.0f ? static_cast<uint16_t>(48.0f / sampleRate * 1e6f + 0.5f) : 0;
    l.heapFree = static_cast<uint32_t>(HeapFreeBytes());
    l.heapReserve = static_cast<uint32_t>(kHeapReserveBytes);
    l.maxChains = static_cast<uint8_t>(config::kMaxChains);
    l.maxSounds = static_cast<uint8_t>(config::kMaxSounds);
    l.maxValues = static_cast<uint8_t>(config::kMaxValues);
    l.maxNodes = static_cast<uint8_t>(chain::kMaxNodes);
    l.maxMappings = static_cast<uint8_t>(chain::kMaxMappings);
    l.maxConfigBytes = static_cast<uint16_t>(store_.MaxConfigurationBytes());
    uint8_t reply[32];
    link.Send(link::MessageType::Limits, seq, reply, limits::WriteLimits(l, reply, sizeof(reply)));
}

// ---------------------------------------------------------------------------
// Settings in the control app (protocol version 11)

bool AppLink::SendSettings(link::Link& link, uint8_t seq) {
    static uint8_t reply[link::kMaxPayload];
    size_t n = describe::WriteSettings(settings_.List(), 0, reply, sizeof(reply));
    return n > 0 && link.Send(link::MessageType::Settings, seq, reply, n);
}

void AppLink::HandleGetSettings(link::Link& link, uint8_t seq, const uint8_t* payload, size_t len) {
    constexpr uint8_t type = static_cast<uint8_t>(link::MessageType::GetSettings);
    static uint8_t reply[link::kMaxPayload];
    size_t n = len == 1 ? describe::WriteSettings(settings_.List(), payload[0], reply, sizeof(reply)) : 0;
    if (n == 0) {
        link.SendError(link::ErrorCode::BadPayload, type, seq);
        return;
    }
    link.Send(link::MessageType::Settings, seq, reply, n);
}

void AppLink::HandleSetSetting(link::Link& link, uint8_t seq, const uint8_t* payload, size_t len) {
    constexpr uint8_t type = static_cast<uint8_t>(link::MessageType::SetSetting);
    if (len != 5) {
        link.SendError(link::ErrorCode::BadPayload, type, seq);
        return;
    }
    EffectParameter* param = settings_.Find(payload[0]);
    float value;
    std::memcpy(&value, payload + 1, sizeof(value));
    if (!param || param->IsInternal() || !std::isfinite(value)) {
        link.SendError(link::ErrorCode::BadPayload, type, seq);
        return;
    }
    // Not in the tuner or before a restart, nor the expression pedal's range
    // while it is being swept. The settings menu shows the change (protocol
    // version 19)
    const bool sweep = param->GetId() == settings::kIdExpHeel || param->GetId() == settings::kIdExpToe;
    if (pedal_.InTuner() || restartPending_ || (sweep && settings_.Sweeping())) {
        link.SendError(link::ErrorCode::BadState, type, seq);
        return;
    }
    // Heel and toe too close are refused
    if (!settings_.SetFromApp(param, value, System::GetNow())) {
        link.SendError(link::ErrorCode::BadPayload, type, seq);
        return;
    }
    pedal_.ApplySettings();
    settings_.ClearChanged();  // The reply tells the app
    SendSettings(link, seq);
}

// ---------------------------------------------------------------------------
// An effect type described by key (protocol version 12)

void AppLink::HandleDescribeType(link::Link& link, uint8_t seq, const uint8_t* payload, size_t len) {
    constexpr uint8_t type = static_cast<uint8_t>(link::MessageType::DescribeType);
    // start u16, then the key with its length byte
    if (len < 4 || payload[2] == 0 || payload[2] >= config::kKeyLen || len != 3u + payload[2]) {
        link.SendError(link::ErrorCode::BadPayload, type, seq);
        return;
    }
    char key[config::kKeyLen];
    std::memcpy(key, payload + 3, payload[2]);
    key[payload[2]] = '\0';
    size_t index = PrimitiveCount();
    for (size_t t = 0; t < PrimitiveCount(); t++) {
        if (std::strcmp(PrimitiveKey(t), key) == 0) index = t;
    }
    if (index == PrimitiveCount()) {
        link.SendError(link::ErrorCode::BadPayload, type, seq);
        return;
    }
    // Captured at startup, so nothing is built: a type whose pool the
    // configuration uses up is described all the same
    const describe::TypeDescriptions& types = builder_.TypeDescriptions();
    if (!types.Captured(index)) {
        link.SendError(link::ErrorCode::NotSupported, type, seq);  // Not built at startup
        return;
    }
    static uint8_t reply[link::kMaxPayload];
    size_t n = types.WritePage(index, key, ReadU16(payload), reply, sizeof(reply));
    if (n == 0) {
        link.SendError(link::ErrorCode::BadPayload, type, seq);  // Start past the end
        return;
    }
    link.Send(link::MessageType::TypeDescription, seq, reply, n);
}

void AppLink::HandleGetCosts(link::Link& link, uint8_t seq, const uint8_t* payload, size_t len) {
    constexpr uint8_t type = static_cast<uint8_t>(link::MessageType::GetCosts);
    if (len != 2 || payload[0] > static_cast<uint8_t>(limits::Table::Chains)) {
        link.SendError(link::ErrorCode::BadPayload, type, seq);
        return;
    }
    limits::Table table = static_cast<limits::Table>(payload[0]);
    float blockTicks = builder_.BlockTicks();
    const std::vector<EffectCost>& primitiveCosts = builder_.PrimitiveCosts();
    const std::vector<uint8_t>& primitiveUses = builder_.PrimitiveUses();
    const std::vector<EffectCost>& effectCosts = builder_.EffectCosts();
    auto toEntry = [&](const EffectCost& cost, limits::CostEntry& e) {
        e.heapBytes = cost.heapBytes;
        e.externalBytes = cost.externalBytes;
        if (cost.measured) {
            e.defaultPerMille = limits::PerMille(cost.defaultTicks, blockTicks);
            e.maxPerMille = limits::PerMille(cost.maxTicks, blockTicks);
        }
    };
    static limits::CostEntry entries[config::kMaxChains > 32 ? config::kMaxChains : 32];
    size_t total = 0;
    if (table == limits::Table::EffectTypes) {
        total = primitiveCosts.size() < 32 ? primitiveCosts.size() : 32;
        for (size_t t = 0; t < total; t++) {
            limits::CostEntry& e = entries[t];
            e = limits::CostEntry{};
            e.key = PrimitiveKey(t);
            size_t limit = PrimitiveInstanceLimit(e.key);
            e.limit = limit < limits::kNoLimit ? static_cast<uint8_t>(limit) : limits::kNoLimit;
            e.used = t < primitiveUses.size() ? primitiveUses[t] : 0;
            toEntry(primitiveCosts[t], e);
            if (primitiveCosts[t].measured) {
                e.monoDefaultPerMille = limits::PerMille(primitiveCosts[t].monoDefaultTicks, blockTicks);
                e.monoMaxPerMille = limits::PerMille(primitiveCosts[t].monoMaxTicks, blockTicks);
            }
        }
    } else {
        total = effectCosts.size() < config::kMaxChains ? effectCosts.size() : config::kMaxChains;
        for (size_t i = 0; i < total; i++) {
            entries[i] = limits::CostEntry{};
            toEntry(effectCosts[i], entries[i]);
        }
    }
    static uint8_t reply[link::kMaxPayload];
    size_t n = limits::WriteCostsPage(table, entries, total, payload[1], reply, sizeof(reply));
    if (n == 0) {
        link.SendError(link::ErrorCode::BadPayload, type, seq);
        return;
    }
    link.Send(link::MessageType::Costs, seq, reply, n);
}

} // namespace perspective
