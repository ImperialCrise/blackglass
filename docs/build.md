# Build Blackglass

You need a Mac with Xcode, Python 3 and [Qt 6.11](https://www.qt.io/download-qt-installer-oss) with `qmake` in your `PATH`.

```bash
git clone --recursive https://github.com/ImperialCrise/blackglass.git
cd blackglass
bash scripts/build-mac.sh
```

The app is in `build/Blackglass.app`. For an Intel Mac, add `ARCHS="x86_64 arm64"` before `bash` (not tested).

GitHub does the same on every push: see [`mac.yml`](../.github/workflows/mac.yml). It also tests the reconnection, the
video display and the notch menu on a real macOS.

## Where things are

| Folder | Content |
|---|---|
| `app/streaming/menu` | The notch menu: drawing, gestures, the window layer |
| `app/streaming/relay` | The link with the PC companion, the clipboard, the microphone and the camera |
| `app/streaming/input/macshortcuts.*` | Mac shortcuts translated for Windows |
| `app/streaming/reconnector.*` | Automatic reconnection |
| `app/gui` | The screens of the app |
| `app/languages/blackglass_*.json` | Translations |
| `tools` | Tests and previews that run without a PC |

## Add a language

Copy `app/languages/blackglass_fr.json`, translate the right-hand side, add the file to `app/resources.qrc` and the
language to `SettingsView.qml`. A sentence you leave out stays in English.

## Try the menu without a PC

```bash
BLACKGLASS_MENU_DEMO=1 build/Blackglass.app/Contents/MacOS/Blackglass
```
