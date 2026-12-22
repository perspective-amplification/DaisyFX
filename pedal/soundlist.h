// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Oliver Gardiner
#ifndef PERSPECTIVE_PEDAL_SOUNDLIST_H
#define PERSPECTIVE_PEDAL_SOUNDLIST_H

// The pedal's sound list (docs/design/sounds.md): the sounds, which one is
// playing and whether its values differ from what is saved, storing the
// list, the version a paged read checks, and the sound menu. Switching to a
// sound is Perspective's: it changes the effect that plays. The menu tells
// Perspective what to do after a push (MenuResult).

#include <cstddef>
#include <cstdint>
#include <vector>

#include "../core/config/config.h"

namespace perspective {

class Effect;
class Hardware;
class PedalStore;

class SoundList {
public:
    // What Perspective does after a push in the menu
    struct MenuResult {
        enum class Action {
            None,    // The menu drew its row
            Show,    // Redraw the sound: the menu closed or the list changed
            Select,  // Select sound index: the menu closed
        };
        Action action = Action::None;
        size_t index = 0;
    };

    // effects is the built effects, which the list names its chains from
    SoundList(Hardware& hardware, PedalStore& store, const std::vector<Effect*>& effects);

    const std::vector<config::Sound>& Sounds() const { return sounds_; }
    size_t Count() const { return sounds_.size(); }
    size_t Current() const { return current_; }
    // The playing sound's values differ from the saved ones: the title shows *
    bool Edited() const { return edited_; }
    // Changes with the list, so a paged read can tell
    uint16_t Version() const { return version_; }
    // Where the version starts, before Load(): a random value at each startup
    // (protocol version 16; SoundListVersionStart())
    void StartVersionAt(uint16_t start) { version_ = start; }

    // Loads the stored list, or makes one from the configuration's sounds,
    // which is stored only once it changes (protocol version 22)
    void Load(const config::Configuration& configuration);
    // Makes index the current sound (in range), not edited, and returns it
    const config::Sound& Select(size_t index);
    // After an edit: whether the values now differ from the saved sound
    void NoteEdited(Effect* current);
    void ShowTitle();

    // Writes the list if the menu changed it, outside event handling
    void ServicePendingSave();
    // Stores the list if it is still the configuration's own, before an
    // upload without sounds, which must leave the list as it is
    bool EnsureStored() { return stored_ || Save(false); }
    // Deletes the stored list, for RESTORE_DEFAULTS; the one in use stays
    // until the restart. UndoForget() stores it again, if one was stored
    bool Forget();
    void UndoForget() { if (stored_) Save(false); }
    // Drops a write the menu queued: the list is being replaced
    void CancelPendingSave() { pendingSave_ = false; }
    // Replaces the list with incoming and stores it; incoming gets the old
    // one. On failure the stored list stays, and false
    bool Replace(std::vector<config::Sound>& incoming);
    // Saves the current values into the current sound and stores the list
    // at once; wasEdited says whether the title showed *. False, with the
    // sound as it was, if the write failed
    bool SaveCurrent(Effect* current, bool& wasEdited);

    // The sound menu: holding switch 1 opens it, encoder 2 turns and pushes
    bool MenuOpen() const { return menuOpen_; }
    void OpenMenu();
    // Leaves the menu; cancel puts a sound being moved back where it was.
    // Perspective redraws the sound after
    void CloseMenu(bool cancel);
    void TurnMenu(int steps);
    // current is the playing effect, or nullptr; currentChain its index
    MenuResult PushMenu(Effect* current, size_t currentChain);
    void ShowMenuRow();

private:
    bool Save(bool dry);
    // After any change to sounds_: GET_SOUNDS readers see a new list version
    void NoteChanged() { version_++; }
    // Logs each sound that cannot be played, and why
    void LogInvalid() const;

    enum class MenuItem { SAVE, SAVE_AS_NEW, NEW_SOUND, MOVE, REVERT, DELETE, COUNT };
    enum class MenuStep { CHOOSE, PICK_CHAIN, MOVING, CONFIRM_DELETE };

    Hardware& hardware_;
    PedalStore& store_;
    const std::vector<Effect*>& effects_;

    std::vector<config::Sound> sounds_;
    size_t current_ = 0;
    bool edited_ = false;
    bool stored_ = false;       // Flash holds a list; if not, this is the configuration's own
    bool pendingSave_ = false;  // Write the list from ServicePendingSave()
    uint16_t version_ = 1;

    bool menuOpen_ = false;
    int menuItem_ = 0;
    MenuStep menuStep_ = MenuStep::CHOOSE;
    size_t menuChain_ = 0;           // PICK_CHAIN: the chain shown
    size_t moveFrom_ = 0;            // MOVING: where the sound was
    const char* menuNote_ = nullptr; // Shown once in place of the item, for example "List full"
};

} // namespace perspective

#endif // PERSPECTIVE_PEDAL_SOUNDLIST_H
