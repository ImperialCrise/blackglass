<img src="docs/images/icon.png" width="112" alt="">

# Blackglass

**Your Windows PC, full screen on your Mac, controlled from the notch.**

![The Blackglass menu opening from the MacBook notch](docs/images/notch-menu.gif)

Blackglass is a Mac app that shows your Windows PC pixel for pixel, with very low delay. It is a fork of
[Moonlight](https://github.com/moonlight-stream/moonlight-qt) and connects to
[Sunshine](https://github.com/LizardByte/Sunshine), the free streaming server you install on the PC.
There is no account, no subscription, and no server in the middle: your Mac talks directly to your PC.

**[Install it in about 20 minutes](docs/install.md)** · [Download](https://github.com/ImperialCrise/blackglass/releases) · [PC companion](https://github.com/ImperialCrise/blackglass-companion)

## What it adds to Moonlight

### The notch

Push the pointer against the top of the screen and the menu flows out of the notch. The rest of the time, the
notch quietly shows the frame rate and the network delay. A small light crosses the line while the PC answers,
and stops when it does not.

![Live frame rate and delay on each side of the notch](docs/images/notch-island.png)

In a window, a small white bar at the top of the picture does the same: hover it to open the menu and go back to full screen.

When Windows shows something useful right behind the notch (the capture tool, a recording or screen sharing bar...), the
picture slides down to clear it, then goes back up. Swipe two fingers on the notch, or press Cmd + Control + ↓ or ↑, to do it yourself.

Choose **Desktop** or **Game**, and the notch tells you what just changed:

![Switching to Game mode, then back to the desktop](docs/images/notch-modes.gif)

When a Windows app wants your microphone or camera, the notch asks first:

![Discord asks for the microphone, and the notch lets you allow it](docs/images/notch-question.gif)

Behind the arrow: microphone, camera, sending files, all windows, Start, statistics and more.
On a Mac without a notch, the menu drops from the top edge.

![The whole menu](docs/images/notch-menu-more.png)

### It feels like one computer

- **Pixel-perfect picture.** The PC takes the exact resolution of your Mac, including the strips beside the notch.
- **Mac shortcuts.** Cmd + C, V, A or Z do what you expect in Windows. In Game mode, keys stay untouched.
- **Zero-lag pointer.** In Desktop mode the Mac draws the cursor itself, with the shape Windows wants. \*
- **Shared clipboard.** Copy on one side, paste on the other: text and pictures. \*
- **Automatic Game mode.** A game fills the PC screen, the mouse switches to game mode by itself. \*
- **Files and screenshots.** Send files to the PC; Mac screenshots are ready to paste in Windows. \*
- **Microphone and camera.** Windows apps see your Mac's microphone and camera, only while they use them. \*

\* Needs the small [PC companion](https://github.com/ImperialCrise/blackglass-companion). Everything else works with Sunshine alone.

### It comes back by itself

- **Wake and connect.** One button wakes the sleeping PC and opens it as soon as it answers.
- **Reconnects.** When the Wi-Fi drops, your screen returns by itself, for up to five minutes.
- **Six languages.** English, French, Spanish, German, Italian and Portuguese.

![Three PCs on the home screen, one of them asleep](docs/images/home.png)

### The PC side is just as simple

[Blackglass Companion](https://github.com/ImperialCrise/blackglass-companion) sits near the clock and takes care of Sunshine for you.
Allowing a new Mac takes four digits:

<img src="docs/images/companion.gif" width="460" alt="The companion's panel: a Mac asks to connect, the code is typed, the Mac is allowed">

<sub>The animations show the real interface, over a demo desktop and a demo game.</sub>

## What you need

| | |
|---|---|
| **Mac** | Apple Silicon, macOS 13 or later |
| **PC** | Windows 10 or 11 with a graphics card from about 2016 or later (Windows 11 for the camera) |
| **Network** | Both on the same network, or a VPN to your home. A cable on the PC helps a lot. |

## Security

- Only a Mac you approved with a four-digit code can connect. Keyboard, mouse and sound are encrypted.
- On your home network, Sunshine sends the picture unencrypted by default, to save time. To encrypt it too, set
  `lan_encryption_mode = 2` in Sunshine's configuration. Away from home, your VPN encrypts everything.
- The companion accepts the same approved Macs, over TLS, and refuses connections from the Internet.
- **Do not open ports on your router.** Away from home, use a VPN such as WireGuard or Tailscale. The guide explains how.
- The microphone and camera are off until you allow them, in the menu or when the notch asks.
- Clipboard content that a password manager marks as secret is never sent to the other side.
- No account and no usage data. Like Moonlight, the app asks Moonlight's public servers for the controller list, the
  compatibility list, your public address, and a port test when a connection fails.

The download is not signed with a paid Apple certificate, so macOS asks you to confirm the first launch.
You can also [build it yourself](docs/build.md).

## Credits and license

Blackglass is an independent project, built on the work of the
[Moonlight](https://github.com/moonlight-stream/moonlight-qt) and
[Sunshine](https://github.com/LizardByte/Sunshine) teams, and is not affiliated with them.
Please report Blackglass problems here, not to them. License: [GPL v3](LICENSE).
