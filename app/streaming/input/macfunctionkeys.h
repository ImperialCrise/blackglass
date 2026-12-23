#pragma once

// Without the fn key, F4 is not F4 for macOS but the Spotlight key. Held with Cmd, it is
// Alt + F4 one is after: this turns it back into F4 for as long as the object lives.
class MacFunctionKeys
{
public:
    MacFunctionKeys();
    ~MacFunctionKeys();
    MacFunctionKeys(const MacFunctionKeys&) = delete;
    MacFunctionKeys& operator=(const MacFunctionKeys&) = delete;

    // For the tests: Cmd + the Spotlight key, sent to this application only, or as the keyboard would
    static void pressSpotlightKey(int keyCode, bool likeKeyboard);

private:
    void* m_Monitor;
};
