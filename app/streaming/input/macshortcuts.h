#pragma once

#include "SDL_compat.h"

#include <QHash>
#include <QVector>

// Mac keyboard to Windows keyboard: Cmd + C gives Ctrl + C, Cmd + Tab gives Alt + Tab,
// Option + arrow jumps one word. Each Mac key is rewritten before being sent.
class MacShortcuts
{
public:
    // The keys to send instead of this one, in order
    QVector<SDL_KeyboardEvent> translate(const SDL_KeyboardEvent& event);

    // All keys have just been released
    void reset();

private:
    // What Cmd and Option are currently holding down on the PC
    enum class Role { None, Ctrl, Alt };

    struct Rule {
        SDL_Scancode key;
        Role command;
        Role option;
    };

    Rule ruleFor(const SDL_Keysym& key) const;
    void hold(Role command, Role option, const SDL_KeyboardEvent& source, QVector<SDL_KeyboardEvent>& sent);
    Uint16 modifiers(Uint16 physical) const;

    int m_CommandKeys = 0;
    bool m_OptionDown = false;
    Role m_Command = Role::None;
    Role m_Option = Role::None;
    QHash<int, SDL_Scancode> m_Replaced; // keys pressed, and what was sent
};
