#include "macshortcuts.h"

void MacShortcuts::reset()
{
    *this = MacShortcuts();
}

Uint16 MacShortcuts::modifiers(Uint16 physical) const
{
    // Right Option stays AltGr, to type @ or €
    Uint16 result = physical & ~(KMOD_GUI | KMOD_LALT);
    if (m_Command == Role::Ctrl || m_Option == Role::Ctrl) result |= KMOD_LCTRL;
    if (m_Command == Role::Alt || m_Option == Role::Alt) result |= KMOD_LALT;
    return result;
}

MacShortcuts::Rule MacShortcuts::ruleFor(const SDL_Keysym& key) const
{
    const Rule plain = {key.scancode, m_CommandKeys > 0 ? Role::Ctrl : Role::None, m_OptionDown ? Role::Alt : Role::None};

    if (m_CommandKeys > 0 && !m_OptionDown) {
        switch (key.scancode) {
        case SDL_SCANCODE_F4:
        case SDL_SCANCODE_TAB: return {key.scancode, Role::Alt, Role::None};
        case SDL_SCANCODE_LEFT: return {SDL_SCANCODE_HOME, Role::None, Role::None};
        case SDL_SCANCODE_RIGHT: return {SDL_SCANCODE_END, Role::None, Role::None};
        case SDL_SCANCODE_UP: return {SDL_SCANCODE_HOME, Role::Ctrl, Role::None};
        case SDL_SCANCODE_DOWN: return {SDL_SCANCODE_END, Role::Ctrl, Role::None};
        default: break;
        }
        // The letter, not its position: Q and A are swapped between AZERTY and QWERTY
        if (key.sym == SDLK_q) {
            return {SDL_SCANCODE_F4, Role::Alt, Role::None};
        }
    }
    if (m_OptionDown && m_CommandKeys == 0) {
        switch (key.scancode) {
        case SDL_SCANCODE_LEFT:
        case SDL_SCANCODE_RIGHT:
        case SDL_SCANCODE_BACKSPACE:
        case SDL_SCANCODE_DELETE: return {key.scancode, Role::None, Role::Ctrl};
        default: break;
        }
    }
    return plain;
}

void MacShortcuts::hold(Role command, Role option, const SDL_KeyboardEvent& source, QVector<SDL_KeyboardEvent>& sent)
{
    auto holds = [this](Role role) { return m_Command == role || m_Option == role; };
    const bool hadCtrl = holds(Role::Ctrl), hadAlt = holds(Role::Alt);
    m_Command = command;
    m_Option = option;

    auto send = [&](SDL_Scancode key, Uint8 state) {
        SDL_KeyboardEvent event = source;
        event.type = state == SDL_PRESSED ? SDL_KEYDOWN : SDL_KEYUP;
        event.state = state;
        event.repeat = 0;
        event.keysym.scancode = key;
        event.keysym.sym = key == SDL_SCANCODE_LCTRL ? SDLK_LCTRL : SDLK_LALT;
        event.keysym.mod = modifiers(source.keysym.mod);
        sent.append(event);
    };
    // Press first, release after: Alt released on its own would open the window menu
    if (!hadCtrl && holds(Role::Ctrl)) send(SDL_SCANCODE_LCTRL, SDL_PRESSED);
    if (!hadAlt && holds(Role::Alt)) send(SDL_SCANCODE_LALT, SDL_PRESSED);
    if (hadCtrl && !holds(Role::Ctrl)) send(SDL_SCANCODE_LCTRL, SDL_RELEASED);
    if (hadAlt && !holds(Role::Alt)) send(SDL_SCANCODE_LALT, SDL_RELEASED);
}

QVector<SDL_KeyboardEvent> MacShortcuts::translate(const SDL_KeyboardEvent& event)
{
    QVector<SDL_KeyboardEvent> sent;
    const SDL_Scancode key = event.keysym.scancode;
    const bool pressed = event.state == SDL_PRESSED;

    switch (key) {
    case SDL_SCANCODE_LGUI:
    case SDL_SCANCODE_RGUI:
        m_CommandKeys = pressed ? m_CommandKeys + 1 : qMax(0, m_CommandKeys - 1);
        hold(m_CommandKeys > 0 ? Role::Ctrl : Role::None, m_Option, event, sent);
        return sent;
    case SDL_SCANCODE_LALT:
        m_OptionDown = pressed;
        hold(m_Command, pressed ? Role::Alt : Role::None, event, sent);
        return sent;
    default:
        break;
    }

    SDL_KeyboardEvent changed = event;
    const bool isModifier = key >= SDL_SCANCODE_LCTRL && key <= SDL_SCANCODE_RGUI;
    if (pressed && !isModifier) {
        // macOS sometimes keeps for itself a key released in another application
        if (!(event.keysym.mod & KMOD_GUI)) m_CommandKeys = 0;
        else if (m_CommandKeys == 0) m_CommandKeys = 1;
        m_OptionDown = event.keysym.mod & KMOD_LALT;

        const Rule rule = ruleFor(event.keysym);
        hold(rule.command, rule.option, event, sent);
        changed.keysym.scancode = rule.key;
        m_Replaced.insert(key, rule.key);
    }
    else if (!pressed && m_Replaced.contains(key)) {
        // Release the key actually sent, even if Cmd was let go first
        changed.keysym.scancode = m_Replaced.take(key);
    }
    changed.keysym.mod = modifiers(event.keysym.mod);
    sent.append(changed);
    return sent;
}
