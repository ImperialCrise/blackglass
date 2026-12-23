# Install Blackglass

Plan about 20 minutes, sitting next to both computers. Steps 1 to 4 are enough to see your PC on your Mac.
The others make it nicer.

| Step | Where | Needed? |
|---|---|---|
| [1. Sunshine](#1-install-sunshine-on-the-pc) | PC | Yes |
| [2. Companion](#2-install-blackglass-companion-on-the-pc) | PC | Recommended: simple panel, clipboard, microphone, camera and files |
| [3. Blackglass](#3-install-blackglass-on-the-mac) | Mac | Yes |
| [4. Pairing](#4-connect-them) | Both | Yes |
| [5. Virtual screen](#5-give-the-pc-a-screen-made-for-your-mac) | PC | For a perfect fit |
| [6. Waking the PC](#6-wake-the-pc-from-the-mac) | PC | To leave it asleep |
| [7. Away from home](#7-use-it-away-from-home) | Both | To use it elsewhere |

## 1. Install Sunshine on the PC

Sunshine is the engine that captures the PC screen and sends it to your Mac. You install it once, then the companion takes care of it.

Download the Windows installer from the [Sunshine releases](https://github.com/LizardByte/Sunshine/releases/latest) and run it. Keep the default choices.

> **Controllers:** to use a gamepad, the PC also needs [ViGEmBus](https://github.com/nefarius/ViGEmBus/releases/latest).

## 2. Install Blackglass Companion on the PC

[Blackglass Companion](https://github.com/ImperialCrise/blackglass-companion) puts everything about your Mac in one panel, near the clock.
It also adds the shared clipboard, files, microphone, camera, the zero-lag pointer and the automatic Game mode.

1. Download `BlackglassCompanion.zip` from its [releases](https://github.com/ImperialCrise/blackglass-companion/releases) and extract it.
2. Double-click **BlackglassCompanion.exe** and accept. Windows may show a blue warning, because the program is not signed: click **More info → Run anyway**.
3. Its panel opens by itself. Later, click its icon near the clock. Windows may keep it behind the **^** arrow: drag it out to always see it.
4. **For the microphone only:** install [VB-CABLE](https://vb-audio.com/Cable/), a free virtual microphone. In your Windows apps, choose **CABLE Output** as the microphone.

<img src="images/companion.gif" width="460" alt="The companion's panel on the PC">

The companion hides Sunshine's own icon. If Sunshine was already set up, the panel asks for its user name and password once.
On a new Sunshine, it creates them for you: **Advanced** opens Sunshine's own page and copies the password (the name is `blackglass`).

The microphone and camera stay off until a Windows app needs them: the notch then asks you, for example "Discord wants your mic". You can also turn them on in the Blackglass menu. A dot shows when Windows is really using them.

## 3. Install Blackglass on the Mac

1. Download `Blackglass.zip` from the [releases](https://github.com/ImperialCrise/blackglass/releases), open it, and drag **Blackglass** into **Applications**.
2. Open it. macOS says it cannot check the app, because it is not signed with a paid Apple certificate. Close the message.
3. Open **System Settings → Privacy & Security**, scroll down, and click **Open Anyway**. You only do this once: later versions install from the app.
4. When macOS asks for access to the **local network**, click **Allow**. Without it, Blackglass cannot find the PC.

**Later versions:** an **Update** button appears at the top of Blackglass when one is out. It checks that the download is authentic, replaces the app and opens it again. Your PC stays paired. The old version goes to the Trash. You can turn this off in **Settings → App**.

## 4. Connect them

Both computers must be on the same network.

![The first start: the PC is found, then allowed with a code](images/first-start.gif)

1. Your PC appears by itself. If it does not, click **Add a PC** and type the address shown in the companion's panel.
2. Click **Allow this Mac**. Blackglass shows a four-digit code.
3. On the PC, the companion opens and asks for this code. Type it. Without the companion, open <https://localhost:47990>, go to the **PIN** page, and type it there.
4. Click **Connect**.

![The pairing code](images/pairing.png)

You are on your PC. Four things to know:

- **Open the menu:** push the pointer against the top of the screen, in the middle. On a MacBook, it comes out of the notch.
- **Leave:** open the menu and click **Disconnect**, or press Ctrl + Option + Shift + Q.
- **Play:** choose **Game** in the menu. The mouse then turns freely, as a game expects. Choose **Desktop** for everything else.
- **Reach what the notch hides:** swipe down with two fingers on the notch, or press Cmd + Control + ↓. Swipe up, or Cmd + Control + ↑, to go back. With the companion, it happens by itself for the capture tool and most bars.

![The menu](images/notch-menu.gif)

## 5. Give the PC a screen made for your Mac

A PC monitor rarely has the shape of a MacBook screen. A virtual screen fixes that: Windows gets an extra display with
exactly your Mac's pixels, and it also works with the monitor off or unplugged.

1. Install [Virtual Display Driver](https://github.com/VirtualDrivers/Virtual-Display-Driver).
2. Add your Mac's resolution to its settings. Blackglass shows it in **Settings → Picture**, for example 2560 × 1664 on a MacBook Air 13". If you plug monitors into the Mac, add their resolutions too, such as 3840 × 2160: Blackglass asks for the size of the screen it is on.
3. In the companion's panel, click **Advanced**, open **Configuration → Audio/Video**, set the display to the virtual one, and choose to activate **only** that display during a session.
4. In Blackglass, keep **Whole screen** selected in **Settings → Picture**, and **Match the PC resolution** on in **Settings → App**.

![Picture settings](images/settings-picture.png)

Your PC monitors turn off while you are connected, which also hides your work from people near the PC. They come back when you leave.

## 6. Wake the PC from the Mac

Blackglass can wake a **sleeping** PC with a network signal called Wake-on-LAN. This works best when the PC uses a network cable.

1. On the PC, open **Device Manager → Network adapters →** your card **→ Properties → Power Management**. Tick **Allow this device to wake the computer** and **Only allow a magic packet to wake the computer**.
2. In the BIOS, turn on **Wake on LAN** (sometimes called *Power on by PCI-E*).
3. Connect once from Blackglass, so that it learns the address of the network card.
4. Put the PC to sleep and click **Wake and connect** in Blackglass.

Waking a PC that is completely **off** depends on its motherboard. Sleep is more reliable, and the companion keeps the PC
awake while your Mac is connected.

## 7. Use it away from home

**Do not open Sunshine's ports on your router.** Use a VPN: your Mac then behaves as if it were at home, and nobody else can reach your PC.
Choose one:

- **Your router has a VPN server** (many do: Fritz!Box, Freebox, ASUS, UniFi…): create a WireGuard profile there and import it in the [WireGuard app](https://apps.apple.com/app/wireguard/id1451685025) on the Mac.
- **It does not:** install [Tailscale](https://tailscale.com/download) on both computers and sign in with the same account. Then add your PC in Blackglass with its Tailscale address.

Turn the VPN on before you open Blackglass. On the home screen, choose **Away** to lower the bitrate.

### Waking the PC from elsewhere

The wake signal does not travel through a VPN. Something that stays on at home has to send it. In **Settings → Wake-up**, choose:

- **Freebox:** link it once from home, and accept on its screen.
- **Web link:** Blackglass opens an address of your choice, such as a [Home Assistant](https://www.home-assistant.io/integrations/wake_on_lan/) webhook or an [UpSnap](https://github.com/seriousm4x/UpSnap) link. `{mac}` is replaced by the address of the PC's network card. Keep that address reachable only through your VPN.
- **Neither:** set the PC to stay awake, or leave a small device at home that can wake it.

![Wake-up settings](images/settings-wake.png)

## When something is wrong

| What you see | What to do |
|---|---|
| The picture stutters although the connection is fast | AirDrop and AirPlay make the Mac leave the Wi-Fi for a moment, twice a second. Blackglass tells you when it happens. Turn off AirDrop and AirPlay Receiver in **System Settings → General → AirDrop & Handoff**, or plug in a network cable. |
| The PC does not appear | Allow Blackglass in **System Settings → Privacy & Security → Local Network**, then add the PC by its IP address. Public and guest Wi-Fi networks often block devices from seeing each other. |
| The picture stutters | Turn off **Low Power Mode** on the Mac: it halves the frame rate. Then lower the bitrate. Prefer 5 GHz Wi-Fi, and a cable on the PC. |
| Black bars, or a picture that does not fill a monitor plugged into the Mac | Add the resolution of this monitor to the virtual screen of the PC (step 5), then reconnect. |
| Text looks blurry | Turn on **Sharp text (4:4:4)** and pick **Whole screen**. In Windows, choose the scaling you like: 150 % suits a MacBook. |
| The mouse spins or gets stuck in a game | Switch to **Game** in the menu. |
| A game ignores the mouse | See [the virtual USB mouse](https://github.com/ImperialCrise/blackglass-companion#virtual-usb-mouse). Keep it off for online games with anti-cheat. |
| No clipboard, microphone or camera | Check that the companion is installed, then reconnect. If you reinstalled Sunshine, install the companion again. |
| The PC does not wake | Put it to sleep instead of shutting it down, and check step 6. |
| The screen freezes, then returns | The network dropped. Blackglass reconnects by itself for five minutes. |

## Remove everything

- **Mac:** move Blackglass to the Trash.
- **PC:** Windows **Settings → Apps → Installed apps**, then uninstall Blackglass Companion and Sunshine.
