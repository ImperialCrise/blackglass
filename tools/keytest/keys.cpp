// Checks what Windows receives for each Mac shortcut.
// g++ -std=c++17 -I<SDL2> -I<Qt> keys.cpp ../../app/streaming/input/macshortcuts.cpp -lQt6Core
#include "../../app/streaming/input/macshortcuts.h"

#include <QSet>
#include <QStringList>
#include <cstdio>

static int s_Failures = 0;

static QString nameOf(SDL_Scancode key)
{
    switch (key) {
    case SDL_SCANCODE_LCTRL: return "Ctrl";
    case SDL_SCANCODE_LALT: return "Alt";
    case SDL_SCANCODE_RALT: return "AltGr";
    case SDL_SCANCODE_LSHIFT: return "Shift";
    case SDL_SCANCODE_LGUI: return "Win";
    case SDL_SCANCODE_TAB: return "Tab";
    case SDL_SCANCODE_HOME: return "Home";
    case SDL_SCANCODE_END: return "End";
    case SDL_SCANCODE_LEFT: return "Left";
    case SDL_SCANCODE_F4: return "F4";
    default: return key >= SDL_SCANCODE_A && key <= SDL_SCANCODE_Z ? QString(QChar('A' + key - SDL_SCANCODE_A)) : QString::number(key);
    }
}

class Keyboard
{
public:
    void press(SDL_Scancode key, SDL_Keycode sym = 0) { set(key, true, sym); }
    void release(SDL_Scancode key, SDL_Keycode sym = 0) { set(key, false, sym); }
    // A key swallowed by macOS: it changes without us knowing
    void loseRelease(SDL_Scancode key) { m_Held.remove(key); }

    void expect(const char* what, const QString& expected, bool nothingHeld = true)
    {
        const QString got = m_Sent.join(' ');
        const bool good = got == expected && (!nothingHeld || m_Windows.isEmpty()) && m_ModifiersMatch;
        std::printf("%s %s\n", good ? "ok  " : "KO  ", what);
        if (!good) {
            std::printf("     got      %s\n     expected %s%s\n", qPrintable(got), qPrintable(expected), m_ModifiersMatch ? "" : " (wrong modifiers)");
            s_Failures++;
        }
        m_Sent.clear();
        m_ModifiersMatch = true;
    }

private:
    void set(SDL_Scancode key, bool down, SDL_Keycode sym)
    {
        down ? (void)m_Held.insert(key) : (void)m_Held.remove(key);
        SDL_KeyboardEvent event = {};
        event.type = down ? SDL_KEYDOWN : SDL_KEYUP;
        event.state = down ? SDL_PRESSED : SDL_RELEASED;
        event.keysym.scancode = key;
        event.keysym.sym = sym;
        const QPair<SDL_Scancode, int> modifiers[] = {{SDL_SCANCODE_LGUI, KMOD_LGUI}, {SDL_SCANCODE_LALT, KMOD_LALT}, {SDL_SCANCODE_RALT, KMOD_RALT},
                                                       {SDL_SCANCODE_LSHIFT, KMOD_LSHIFT}, {SDL_SCANCODE_LCTRL, KMOD_LCTRL}};
        for (const auto& modifier : modifiers) {
            if (m_Held.contains(modifier.first)) event.keysym.mod |= modifier.second;
        }
        for (const SDL_KeyboardEvent& sent : m_Shortcuts.translate(event)) {
            const SDL_Scancode code = sent.keysym.scancode;
            const bool pressed = sent.state == SDL_PRESSED;
            m_Sent.append((pressed ? "+" : "-") + nameOf(code));
            pressed ? (void)m_Windows.insert(code) : (void)m_Windows.remove(code);
            const bool letter = code < SDL_SCANCODE_LCTRL;
            if (letter && (bool(sent.keysym.mod & KMOD_CTRL) != m_Windows.contains(SDL_SCANCODE_LCTRL) ||
                           bool(sent.keysym.mod & KMOD_LALT) != m_Windows.contains(SDL_SCANCODE_LALT) || (sent.keysym.mod & KMOD_GUI))) {
                m_ModifiersMatch = false;
            }
        }
    }

    MacShortcuts m_Shortcuts;
    QSet<int> m_Held, m_Windows;
    QStringList m_Sent;
    bool m_ModifiersMatch = true;
};

int main()
{
    const auto cmd = SDL_SCANCODE_LGUI, option = SDL_SCANCODE_LALT;
    Keyboard keys;
    keys.press(cmd); keys.press(SDL_SCANCODE_Q, SDLK_a); keys.release(SDL_SCANCODE_Q, SDLK_a); keys.release(cmd);
    keys.expect("Cmd + A on a French keyboard", "+Ctrl +Q -Q -Ctrl");
    keys.press(cmd); keys.press(SDL_SCANCODE_C, SDLK_c); keys.release(cmd); keys.release(SDL_SCANCODE_C, SDLK_c);
    keys.expect("Cmd released before the letter", "+Ctrl +C -Ctrl -C");
    keys.press(cmd); keys.press(SDL_SCANCODE_TAB); keys.release(SDL_SCANCODE_TAB); keys.press(SDL_SCANCODE_TAB); keys.release(SDL_SCANCODE_TAB);
    keys.expect("Cmd + Tab twice: Alt stays held", "+Ctrl +Alt -Ctrl +Tab -Tab +Tab -Tab", false);
    keys.release(cmd);
    keys.expect("then released: the window is chosen", "-Alt");
    keys.press(cmd); keys.press(SDL_SCANCODE_LEFT); keys.release(cmd); keys.release(SDL_SCANCODE_LEFT);
    keys.expect("Cmd + Left: start of line", "+Ctrl -Ctrl +Home -Home");
    keys.press(cmd); keys.press(SDL_SCANCODE_RIGHT); keys.release(SDL_SCANCODE_RIGHT); keys.press(SDL_SCANCODE_C, SDLK_c); keys.release(SDL_SCANCODE_C, SDLK_c); keys.release(cmd);
    keys.expect("Cmd held: end of line then copy", "+Ctrl -Ctrl +End -End +Ctrl +C -C -Ctrl");
    keys.press(option); keys.press(SDL_SCANCODE_LEFT); keys.release(SDL_SCANCODE_LEFT); keys.release(option);
    keys.expect("Option + Left: previous word, without opening the menu", "+Alt +Ctrl -Alt +Left -Left -Ctrl");
    keys.press(cmd); keys.press(SDL_SCANCODE_A, SDLK_q); keys.release(SDL_SCANCODE_A, SDLK_q); keys.release(cmd);
    keys.expect("Cmd + Q on a French keyboard: close", "+Ctrl +Alt -Ctrl +F4 -F4 -Alt");
    keys.press(cmd); keys.press(SDL_SCANCODE_F4); keys.release(SDL_SCANCODE_F4); keys.release(cmd);
    keys.expect("Cmd + F4: close too", "+Ctrl +Alt -Ctrl +F4 -F4 -Alt");
    keys.press(cmd); keys.press(SDL_SCANCODE_LSHIFT); keys.press(SDL_SCANCODE_W, SDLK_z); keys.release(SDL_SCANCODE_W, SDLK_z); keys.release(SDL_SCANCODE_LSHIFT); keys.release(cmd);
    keys.expect("Cmd + Shift + Z", "+Ctrl +Shift +W -W -Shift -Ctrl");
    keys.press(SDL_SCANCODE_RALT); keys.press(SDL_SCANCODE_E, SDLK_e); keys.release(SDL_SCANCODE_E, SDLK_e); keys.release(SDL_SCANCODE_RALT);
    keys.expect("Right Option stays AltGr", "+AltGr +E -E -AltGr");
    keys.press(cmd); keys.loseRelease(cmd); keys.press(SDL_SCANCODE_C, SDLK_c); keys.release(SDL_SCANCODE_C, SDLK_c);
    keys.expect("Cmd released in another application: no stuck key", "+Ctrl -Ctrl +C -C");
    std::printf(s_Failures ? "%d failure(s)\n" : "Shortcuts: all good\n", s_Failures);
    return s_Failures != 0;
}
