#pragma once

namespace ws::menuhotkey {

// The folder menu on a hotkey (GitHub #25): what one press means, by what
// the menu is doing. Pressed with the menu up, it closes it; pressed while
// the one it asked for is still on its way (the folder is being asked for
// on a worker), that one is forgotten, so that two quick presses leave the
// menu closed either way. The menu numbers its asks (FolderMenu::m_asks,
// from double clicks too) and drops the answers to all but the latest: an
// ask of ours that is no longer the latest is forgotten already. Pure
// logic, unit-tested; FolderMenu drives it.
class Toggle {
public:
    enum class Action {
        Open, // ask for the menu, and tell asked() the ask's number
        Close, // dismiss the one up
        Drop, // forget the one on its way: make the menu's asks move on
    };

    // `latestAsk`: the number of the menu's latest ask, whoever made it.
    Action pressed(bool menuOpen, int latestAsk) noexcept
    {
        if (menuOpen) {
            m_ask = 0;
            return Action::Close;
        }
        if (pending(latestAsk)) {
            m_ask = 0;
            return Action::Drop;
        }
        return Action::Open;
    }

    void asked(int ask) noexcept { m_ask = ask; }
    // The ask numbered `ask` was answered: the menu came up, or nothing did.
    void answered(int ask) noexcept
    {
        if (ask == m_ask)
            m_ask = 0;
    }
    // Our ask is on its way still: made, not answered, and still the latest.
    bool pending(int latestAsk) const noexcept { return m_ask != 0 && m_ask == latestAsk; }

private:
    int m_ask = 0; // 0: none of ours on its way
};

// A hotkey modifier still down after its chord, with no key activity behind
// it: a remapper's synthetic release was lost, or a hook took it. A hand on
// the key auto-repeats (the first repeat comes well inside 900 ms) and keeps
// the system's last input fresh; a stuck one gets no input at all. Let go of
// it once `quiet` (no input) has lasted kQuietMs and sinceChordMs has passed
// kSettleMs.
inline bool leftOver(long long sinceChordMs, unsigned long quietMs) noexcept
{
    constexpr long long kSettleMs = 900;
    constexpr unsigned long kQuietMs = 800;
    return sinceChordMs >= kSettleMs && quietMs >= kQuietMs;
}

// Whether a hotkey-opened menu goes to the pointer rather than beside the
// focused control of the window it is for: the pointer is over that window,
// or over the desktop (also when the window found in front is the taskbar
// clicked last: MyKeymap's right button is swallowed, so the desktop never
// got the click that would have put it in front), or that window has no
// focused control at all (the taskbar's client area starts at the screen's
// bottom-left corner, where an anchor beside it put the menu).
inline bool anchorAtPointer(bool pointerOnWindow, bool pointerOnDesktop, bool focusedControl) noexcept
{
    return pointerOnWindow || pointerOnDesktop || !focusedControl;
}

struct Point {
    int x = 0;
    int y = 0;
};

// Where the menu goes when a key, not a click, asked for it (physical
// pixels): under the pointer when that is over the window the menu is for,
// as a context menu would; else inside that window, `inset` from the
// top-left corner of what has the keyboard focus there (the folder view,
// an edit box), where a keyboard-opened context menu goes.
inline Point anchor(bool pointerOnWindow, Point pointer, Point focusedTopLeft, int inset) noexcept
{
    if (pointerOnWindow)
        return pointer;
    return {focusedTopLeft.x + inset, focusedTopLeft.y + inset};
}

} // namespace ws::menuhotkey
