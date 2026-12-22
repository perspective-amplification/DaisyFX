// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#include "soundlist.h"

#include <cstdio>
#include <cstring>
#include <utility>

#include "../hardware.h"
#include "../sounds.h"
#include "../core/link/log.h"
#include "../effects/effect.h"
#include "pedalstore.h"

namespace perspective {

SoundList::SoundList(Hardware& hardware, PedalStore& store, const std::vector<Effect*>& effects)
    : hardware_(hardware), store_(store), effects_(effects) {}

void SoundList::Load(const config::Configuration& configuration) {
    config::Error error = config::Error::None;
    PedalStore::LoadResult result = store_.LoadSounds(sounds_, error);
    stored_ = result == PedalStore::LoadResult::Loaded;
    if (stored_) {
        logging::Info("Sounds: %u loaded", static_cast<unsigned>(sounds_.size()));
        LogInvalid();
        return;
    }
    if (result == PedalStore::LoadResult::Unreadable) {
        logging::Error("Sounds: the stored list does not decode (%s); not used",
                       config::ErrorName(error));
    }

    // None stored: the configuration's sounds, at most a list's worth. Not
    // stored until they change, so a firmware update's new ones are used
    sounds_ = configuration.sounds;
    if (sounds_.size() > config::kMaxSounds) sounds_.resize(config::kMaxSounds);
    if (sounds_.empty() && !effects_.empty()) {
        config::Sound sound;
        std::strncpy(sound.chain, effects_[0]->GetTypeKey(), config::kKeyLen - 1);
        sounds_.push_back(sound);
    }
    logging::Info("Sounds: %u from the configuration", static_cast<unsigned>(sounds_.size()));
    LogInvalid();
}

// Each sound that cannot be played, and why: it shows Invalid and passes
// audio through (SoundIsPlayable()), a sound whose values do not fit its
// chain included (protocol version 15)
void SoundList::LogInvalid() const {
    unsigned invalid = 0;
    for (size_t i = 0; i < sounds_.size(); i++) {
        SoundCheck check = CheckSound(sounds_[i], effects_);
        if (check == SoundCheck::Ok) continue;
        invalid++;
        logging::Warn("Sound %u (%s): invalid, %s", static_cast<unsigned>(i + 1), sounds_[i].chain,
                      SoundCheckText(check));
    }
    if (invalid > 0) logging::Warn("Sounds: %u cannot be played with this configuration", invalid);
}

bool SoundList::Save(bool dry) {
    bool ok = store_.SaveSounds(sounds_, dry);
    if (ok) {
        stored_ = true;
        logging::Info("Sounds: saved (%u sounds)", static_cast<unsigned>(sounds_.size()));
    } else {
        logging::Error("Sounds: saving the list failed");
    }
    return ok;
}

bool SoundList::Forget() {
    if (!store_.DeleteSounds()) return false;
    pendingSave_ = false;
    return true;
}

const config::Sound& SoundList::Select(size_t index) {
    if (index >= sounds_.size()) index = 0;
    current_ = index;
    edited_ = false;
    return sounds_[index];
}

void SoundList::NoteEdited(Effect* current) {
    if (!current || current_ >= sounds_.size()) return;
    const config::Sound& sound = sounds_[current_];
    // The tempo carries over, so it is not an edit unless the sound uses its own
    const EffectParameter* ignore = (sound.flags & config::kSoundUseTempo) ? nullptr : current->GetTempoParameter();
    bool edited = SoundDiffers(sound, current, ignore);
    if (edited != edited_) {
        edited_ = edited;
        ShowTitle();
    }
}

void SoundList::ShowTitle() {
    if (sounds_.empty()) return;
    char title[32];
    std::snprintf(title, sizeof(title), "%u/%u %s%s", static_cast<unsigned>(current_ + 1),
                  static_cast<unsigned>(sounds_.size()), SoundDisplayName(sounds_[current_], effects_),
                  edited_ ? "*" : "");
    hardware_.SetParameterDisplay(0, title, "");
}

void SoundList::ServicePendingSave() {
    if (!pendingSave_) return;
    pendingSave_ = false;
    Save(true);  // Audio passes through dry during the write
}

bool SoundList::Replace(std::vector<config::Sound>& incoming) {
    std::swap(sounds_, incoming);
    if (!Save(true)) {
        std::swap(sounds_, incoming);  // Back to the list that is stored
        return false;
    }
    pendingSave_ = false;  // Anything the menu had queued is replaced
    NoteChanged();
    return true;
}

bool SoundList::SaveCurrent(Effect* current, bool& wasEdited) {
    wasEdited = false;
    if (!current || current_ >= sounds_.size()) return false;
    // As the menu's Save, but written at once
    static config::Sound previous;
    previous = sounds_[current_];
    CaptureSound(current, sounds_[current_]);
    if (!Save(true)) {
        sounds_[current_] = previous;
        return false;
    }
    NoteChanged();
    wasEdited = edited_;
    edited_ = false;
    return true;
}

// ---------------------------------------------------------------------------
// The sound menu

void SoundList::OpenMenu() {
    menuOpen_ = true;
    menuItem_ = 0;
    menuStep_ = MenuStep::CHOOSE;
    menuNote_ = nullptr;
}

void SoundList::CloseMenu(bool cancel) {
    if (cancel && menuStep_ == MenuStep::MOVING && moveFrom_ < sounds_.size()) {
        config::Sound moved = sounds_[current_];
        sounds_.erase(sounds_.begin() + static_cast<long>(current_));
        sounds_.insert(sounds_.begin() + static_cast<long>(moveFrom_), moved);
        current_ = moveFrom_;
        NoteChanged();
    }
    menuOpen_ = false;
    menuStep_ = MenuStep::CHOOSE;
}

void SoundList::TurnMenu(int steps) {
    if (steps == 0) return;
    menuNote_ = nullptr;
    switch (menuStep_) {
        case MenuStep::CHOOSE: {
            int count = static_cast<int>(MenuItem::COUNT);
            menuItem_ = ((menuItem_ + steps) % count + count) % count;
            break;
        }
        case MenuStep::PICK_CHAIN: {
            int count = static_cast<int>(effects_.size());
            if (count == 0) break;
            menuChain_ = static_cast<size_t>(((static_cast<int>(menuChain_) + steps) % count + count) % count);
            break;
        }
        case MenuStep::MOVING: {
            // Moves the sound up or down the list, shown live
            int to = static_cast<int>(current_) + (steps > 0 ? 1 : -1);
            if (to < 0 || to >= static_cast<int>(sounds_.size())) break;
            std::swap(sounds_[current_], sounds_[static_cast<size_t>(to)]);
            NoteChanged();
            current_ = static_cast<size_t>(to);
            ShowTitle();
            break;
        }
        case MenuStep::CONFIRM_DELETE:
            menuStep_ = MenuStep::CHOOSE;  // Turning away cancels
            break;
    }
    ShowMenuRow();
}

SoundList::MenuResult SoundList::PushMenu(Effect* current, size_t currentChain) {
    MenuResult result;
    switch (menuStep_) {
        case MenuStep::CHOOSE:
            break;
        case MenuStep::PICK_CHAIN: {
            // A new sound on the chosen chain, at its defaults, after this one
            if (menuChain_ >= effects_.size()) return result;
            config::Sound sound;
            std::strncpy(sound.chain, effects_[menuChain_]->GetTypeKey(), config::kKeyLen - 1);
            sound.schemaVersion = effects_[menuChain_]->GetSchemaVersion();
            sounds_.insert(sounds_.begin() + static_cast<long>(current_ + 1), sound);
            pendingSave_ = true;
            NoteChanged();
            menuOpen_ = false;
            menuStep_ = MenuStep::CHOOSE;
            result.action = MenuResult::Action::Select;
            result.index = current_ + 1;
            return result;
        }
        case MenuStep::MOVING:
            pendingSave_ = moveFrom_ != current_;
            NoteChanged();
            CloseMenu(false);
            result.action = MenuResult::Action::Show;
            return result;
        case MenuStep::CONFIRM_DELETE: {
            sounds_.erase(sounds_.begin() + static_cast<long>(current_));
            pendingSave_ = true;
            NoteChanged();
            menuOpen_ = false;
            menuStep_ = MenuStep::CHOOSE;
            result.action = MenuResult::Action::Select;
            result.index = current_ < sounds_.size() ? current_ : sounds_.size() - 1;
            return result;
        }
    }

    bool full = sounds_.size() >= config::kMaxSounds;
    switch (static_cast<MenuItem>(menuItem_)) {
        case MenuItem::SAVE:
            if (!current) {
                menuNote_ = "Invalid";
                break;
            }
            CaptureSound(current, sounds_[current_]);
            edited_ = false;
            pendingSave_ = true;
            NoteChanged();
            CloseMenu(false);
            result.action = MenuResult::Action::Show;
            return result;
        case MenuItem::SAVE_AS_NEW: {
            if (!current || full) {
                menuNote_ = full ? "List full" : "Invalid";
                break;
            }
            // A copy after this one with the current values; this one keeps its saved values
            config::Sound copy = sounds_[current_];
            CaptureSound(current, copy);
            NameForCopy(SoundDisplayName(sounds_[current_], effects_), sounds_, copy.name, sizeof(copy.name));
            sounds_.insert(sounds_.begin() + static_cast<long>(current_ + 1), copy);
            current_++;
            edited_ = false;
            pendingSave_ = true;
            NoteChanged();
            CloseMenu(false);
            result.action = MenuResult::Action::Show;
            return result;
        }
        case MenuItem::NEW_SOUND:
            if (full || effects_.empty()) {
                menuNote_ = "List full";
                break;
            }
            menuStep_ = MenuStep::PICK_CHAIN;
            menuChain_ = current ? currentChain : 0;
            break;
        case MenuItem::MOVE:
            menuStep_ = MenuStep::MOVING;
            moveFrom_ = current_;
            break;
        case MenuItem::REVERT:
            menuOpen_ = false;
            result.action = MenuResult::Action::Select;
            result.index = current_;
            return result;
        case MenuItem::DELETE:
            if (sounds_.size() <= 1) {
                menuNote_ = "Last sound";
                break;
            }
            menuStep_ = MenuStep::CONFIRM_DELETE;
            break;
        case MenuItem::COUNT:
            break;
    }
    ShowMenuRow();
    return result;
}

void SoundList::ShowMenuRow() {
    static const char* const kItems[] = {"Save", "Save as new", "New sound", "Move", "Revert", "Delete"};
    static_assert(sizeof(kItems) / sizeof(kItems[0]) == static_cast<size_t>(MenuItem::COUNT),
                  "a name for each item");
    char value[24];
    const char* label = "Sound:";
    switch (menuStep_) {
        case MenuStep::CHOOSE:
            std::snprintf(value, sizeof(value), "%s", menuNote_ ? menuNote_ : kItems[menuItem_]);
            break;
        case MenuStep::PICK_CHAIN:
            label = "New:";
            std::snprintf(value, sizeof(value), "%s",
                          menuChain_ < effects_.size() ? effects_[menuChain_]->GetName() : "");
            break;
        case MenuStep::MOVING:
            label = "Move:";
            std::snprintf(value, sizeof(value), "%u/%u", static_cast<unsigned>(current_ + 1),
                          static_cast<unsigned>(sounds_.size()));
            break;
        case MenuStep::CONFIRM_DELETE:
            label = "Delete?";
            std::snprintf(value, sizeof(value), "Push again");
            break;
    }
    hardware_.SetParameterDisplay(NUM_DISPLAY_ROWS, label, value);  // The last parameter row's layer
}

} // namespace perspective
