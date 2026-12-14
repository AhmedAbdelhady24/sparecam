# SpareCam

<img src="docs/screenshots/icon.png" width="96" alt="SpareCam icon" />

SpareCam turns an Android phone into a webcam. The phone captures the camera and microphone. The Windows app registers **SpareCam** as a real camera, so Microsoft Teams and the Windows Camera app can select it. The Mac app does the same through a camera extension once it is signed with an Apple Developer team.

This is a clean-room project. It does not use the DroidCam name, assets, or protocol.

**Release packages:** [v0.1.0](https://github.com/AhmedAbdelhady24/sparecam/releases/tag/v0.1.0) — Android APK, macOS `.dmg` / `.zip`, Windows setup installer / `.exe` / `.zip`, and `SpareCam.ico`.

## Screenshots

<p>
  <img src="docs/screenshots/sparecam-ui.gif" width="220" alt="SpareCam Android UI: Camera, Connect, and Picture" />
</p>

Phone walkthrough: camera preview with Start/Stop, Wi-Fi code on Connect, lens and stream controls on Picture.

<p>
  <img src="docs/screenshots/android-camera.png" width="180" alt="Android camera preview" />
  <img src="docs/screenshots/android-connect.png" width="180" alt="Android Connect page" />
  <img src="docs/screenshots/android-picture.png" width="180" alt="Android Picture page" />
</p>

<p>
  <img src="docs/screenshots/macos-window.png" width="640" alt="macOS SpareCam window connected over USB" />
</p>

Desktop: USB / Wi-Fi chips, live phone preview, and one connect action under the card.

## What you need

- Phone: Android 7.0 or newer.
- Windows: Windows 11 22H2 (build 22621) or newer. Windows 10 cannot host this virtual camera.
- Mac: macOS 14 or newer, plus an [Apple Developer Program](https://developer.apple.com/programs/) membership if other apps should see the camera. Without that membership the Mac app still connects and shows a preview.

## Use it

1. Install the Android app and tap **Start**. Allow the camera, microphone, and notification.
2. Leave the phone on the same Wi-Fi as the computer, or plug it in with USB debugging turned on.
3. Open SpareCam on the computer. **USB:** plug in the cable, turn on USB debugging, and tap **Connect USB**. No code. **Wi-Fi:** pick the phone, type the 6-digit code, and tap **Connect Wi-Fi**.
4. On Windows, open Teams or the Camera app and choose **SpareCam**. Windows appends “Windows Virtual Camera” to the name. The camera exists only while the desktop app is running.
5. On Mac, set `DEVELOPMENT_TEAM` in `macos/SpareCam.xcodeproj` to your Team ID, build, copy SpareCam.app to `/Applications`, and tap **Enable system camera**. Approve it in System Settings. Teams, FaceTime, and Photo Booth can then select SpareCam.

Lens, rotation, light, zoom, exposure, white balance, resolution, frame rate, JPEG quality, and buffer mode can be changed on either side. The back camera light is the LED. The front camera light turns the dark edges of the camera screen white. **Latency** is 480p at 15 fps. **Balanced** is 720p at 24 fps. **Quality** is 1080p at 30 fps. All three keep only the newest frame. Pick **smooth** under buffer if Wi-Fi stalls.

The phone microphone is always streamed. Windows and macOS cannot create a new microphone from an ordinary app, so Teams will not list a “SpareCam Microphone” by itself. Install [VB-CABLE](https://vb-audio.com/Cable/) or VoiceMeeter on Windows, or [BlackHole](https://github.com/ExistentialAudio/BlackHole) on Mac, then turn on the virtual-cable switch. In Teams, select that cable’s recording device (on Windows that is usually **CABLE Output**).

## Build from source

Clone the repo first:

```bash
git clone https://github.com/AhmedAbdelhady24/sparecam.git
cd sparecam
```

### Protocol fixture (any OS)

```bash
python3 protocol/tools/check_golden.py
```

### Android

Needs JDK 17+, Android SDK (`ANDROID_HOME`), and platform API 37.

```bash
export ANDROID_HOME="${ANDROID_HOME:-$HOME/Library/Android/sdk}"
export JAVA_HOME="${JAVA_HOME:-/Applications/Android Studio.app/Contents/jbr/Contents/Home}"
cd android
./gradlew :app:testDebugUnitTest :app:assembleDebug
```

Installable APK:

`android/app/build/outputs/apk/debug/app-debug.apk`

```bash
adb install -r app/build/outputs/apk/debug/app-debug.apk
adb shell am start -n com.sparecam.android/.MainActivity
```

### Windows (build on Windows 11)

Needs [.NET 8 SDK](https://dotnet.microsoft.com/download/dotnet/8.0), CMake, and Visual Studio Build Tools with the C++ desktop workload. From an **x64 Native Tools** or Developer PowerShell:

```bat
dotnet test windows\src\SpareCam.Protocol.Tests\SpareCam.Protocol.Tests.csproj

cmake -S windows\src\SpareCam.Source -B windows\src\SpareCam.Source\build -A x64
cmake --build windows\src\SpareCam.Source\build --config Release

dotnet publish windows\src\SpareCam.App\SpareCam.App.csproj -c Release -r win-x64 --self-contained false -o windows\out
copy windows\src\SpareCam.Source\build\Release\SpareCam.Source.dll windows\out\
mkdir windows\native 2>nul
copy windows\src\SpareCam.Source\build\Release\SpareCam.Source.dll windows\native\
dotnet publish windows\src\SpareCam.App\SpareCam.App.csproj -c Release -r win-x64 --self-contained true -p:PublishSingleFile=true -p:IncludeNativeLibrariesForSelfExtract=true -p:EnableCompressionInSingleFile=true -o windows\out-exe
```

Run `windows\out\SpareCam.exe`, or the single-file `windows\out-exe\SpareCam.exe` (embeds the virtual-camera DLL). For the folder build, keep `SpareCam.Source.dll` next to the exe.

**Installer (recommended on Windows):** install [Inno Setup 6](https://jrsoftware.org/isinfo.php), then from an elevated Developer PowerShell:

```powershell
powershell -ExecutionPolicy Bypass -File windows\installer\build.ps1
```

That produces `SpareCam-windows-0.1.0-setup.exe`, which installs under `Program Files\SpareCam`, registers `SpareCam.Source.dll` with `regsvr32`, and adds Start Menu shortcuts. The GitHub Actions Windows workflow builds the same setup exe as an artifact.

If Teams does not list the camera after a portable run, launch once as administrator so the COM source can register for every user.

WPF and the virtual-camera DLL need a Windows toolchain (or the [GitHub Actions Windows workflow](https://github.com/AhmedAbdelhady24/sparecam/actions/workflows/windows.yml)). On macOS/Linux you can still produce a win-x64 single-file exe with the .NET SDK by setting `EnableWindowsTargeting=true` after copying a built `SpareCam.Source.dll` into `windows/native/`.

### macOS

Needs macOS 14+, Xcode or Command Line Tools, and for a system camera an Apple Developer Team ID.

Protocol smoke check:

```bash
swiftc macos/Shared/Protocol.swift protocol/tools/CheckMain.swift -o /tmp/sparecam-check
/tmp/sparecam-check protocol/fixtures/golden.bin
```

Signed app (system camera):

```bash
xcodebuild -project macos/SpareCam.xcodeproj -scheme SpareCam \
  -destination 'platform=macOS' DEVELOPMENT_TEAM=YOURTEAMID build
```

Copy the built `SpareCam.app` to `/Applications`, open it, and tap **Enable system camera**.

Disk image from an installed app:

```bash
./macos/scripts/make-dmg.sh 0.1.0 /Applications/SpareCam.app
```

Unsigned / CI-style compile (preview + Wi-Fi/USB only, no virtual camera for other apps):

```bash
xcodebuild -project macos/SpareCam.xcodeproj -scheme SpareCam \
  -destination 'platform=macOS' CODE_SIGNING_ALLOWED=NO CODE_SIGNING_REQUIRED=NO CODE_SIGN_IDENTITY=- build
```

Or a quick host binary with `swiftc` (Apple silicon example):

```bash
mkdir -p macos/build/cli
SDK=$(xcrun --show-sdk-path)
swiftc -swift-version 5 -O -sdk "$SDK" -target arm64-apple-macosx14.0 \
  -framework SwiftUI -framework AppKit -framework Network -framework SystemExtensions \
  -framework ImageIO -framework CoreGraphics -framework AudioToolbox -framework CoreAudio \
  macos/SpareCam/*.swift macos/Shared/Protocol.swift \
  -o macos/build/cli/SpareCam
```

## Wire protocol

The phone listens on TCP port 4747 and announces itself with a UDP beacon on port 4748. Frames are JPEG. Audio is 48 kHz mono PCM. The byte layout, pairing, and the golden fixture are in [protocol/PROTOCOL.md](protocol/PROTOCOL.md).

## License

MIT. Copyright Ahmed Abdelhady.
