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
and stops when it does not. The open menu also shows the battery of your Mac.

![Live frame rate and delay on each side of the notch](docs/images/notch-island.png)

In a window, a small white bar at the top of the picture does the same: hover it to open the menu and go back to full screen.

When Windows shows something useful right behind the notch (the capture tool, a recording or screen sharing bar...), the
picture slides down to clear it, then goes back up. Swipe two fingers on the notch, or press Cmd + Control + ↓ or ↑, to do it yourself.

Choose **Desktop** or **Game**, and the notch tells you what just changed:

![Switching to Game mode, then back to the desktop](docs/images/notch-modes.gif)

When a Windows app wants your microphone or camera, the notch asks first:

![Discord asks for the microphone, and the notch lets you allow it](docs/images/notch-question.gif)

Click the line under the PC's name to change the bitrate, the frame rate or the size of the picture without disconnecting.
The last image stays on screen for the few seconds it takes, and your PC apps stay open. Sound, scrolling direction and
statistics are there too:

![The settings page: bitrate slider, frames per second, size, sharp text, sound](docs/images/notch-settings.png)

Behind the arrow: microphone, camera, sending files, all windows, Start and more.
On a Mac without a notch, the menu drops from the top edge.

![The whole menu](docs/images/notch-menu-more.png)

What happens on the PC comes to the notch too:

- **Music.** The cover of what is playing sits beside the notch, with little bars that dance. Pause and skip from the menu.
- **Notifications** of Windows drop from the notch, even over a full screen game. If you are looking at another Mac app, macOS shows them.
- **It is finished.** A download, a game that installs or a long render tells you when it ends.

![The menu with the music of the PC](docs/images/notch-music.png)

**Why is it slow?** Click the latency: the page shows how the PC is doing, follows the picture from the PC to the Mac, and says
which one is holding it back, with a button that fixes it. If AirDrop makes the picture stutter, the notch tells you by itself.

![The page about the PC: graphics card, temperature, processor, memory, and the reason of the slowdown](docs/images/notch-status.png)

**Clips.** In Game mode, Cmd + Control + C saves the last 30 seconds in your Movies. Until then they only exist in memory.

### It feels like one computer

- **Pixel-perfect picture.** The PC takes the exact resolution of your Mac, including the strips beside the notch. Plug a monitor into the Mac and go full screen there: the picture takes its size.
- **Mac shortcuts.** Cmd + C, V, A or Z do what you expect in Windows, and Cmd + Q or Cmd + F4 closes the app. In Game mode, the other keys stay untouched.
- **Zero-lag pointer.** In Desktop mode the Mac draws the cursor itself, with the shape Windows wants. \*
- **Shared clipboard.** Copy on one side, paste on the other: text and pictures. \*
- **Automatic Game mode.** A game fills the PC screen, the mouse switches to game mode by itself. \*
- **Files and screenshots.** Send files to the PC; Mac screenshots are ready to paste in Windows. \*
- **Microphone and camera.** Windows apps see your Mac's microphone and camera, only while they use them. \*

\* Needs the small [PC companion](https://github.com/ImperialCrise/blackglass-companion). Everything else works with Sunshine alone.

- **Trackpad gestures.** Three fingers up for all windows, down for the desktop, sideways for the next desktop, pinch to zoom.
  macOS uses three fingers at first: the settings show where to give them to Windows.
- **Files, both ways.** Drop one on the picture to send it to the PC. On the PC, drop it in the "To Mac" folder of the desktop: it lands in your Downloads.
- **Mini window.** The PC in a corner, above your Mac apps, on every space. Double-click to come back.
- **Lighter away from home.** Through a VPN or another network, the picture gets lighter by itself, and remembers what you choose there.
- **In the menu bar.** See whether the PC is on, wake it or open it without looking for the app.
- **Touch ID** to open the PC, and **Windows locked** when you leave, if you turn them on.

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
- Updates are signed with a key that is not on GitHub: Blackglass refuses any other file, and installs nothing without your click.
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
