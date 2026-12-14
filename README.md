# SpareCam

SpareCam turns an Android phone into a webcam. The phone captures the camera and microphone. The Windows app registers **SpareCam** as a real camera, so Microsoft Teams and the Windows Camera app can select it. The Mac app does the same through a camera extension once it is signed with an Apple Developer team.

This is a clean-room project. It does not use the DroidCam name, assets, or protocol.

## What you need

- Phone: Android 7.0 or newer.
- Windows: Windows 11 22H2 (build 22621) or newer. Windows 10 cannot host this virtual camera.
- Mac: macOS 14 or newer, plus an [Apple Developer Program](https://developer.apple.com/programs/) membership if other apps should see the camera. Without that membership the Mac app still connects and shows a preview.

## Use it

1. Install the Android app and tap **Start camera**. Allow the camera, microphone, and notification.
2. Leave the phone on the same Wi-Fi as the computer, or plug it in with USB debugging turned on.
3. Open SpareCam on the computer. **USB:** plug in the cable, turn on USB debugging, and tap **Connect USB**. No code. **Wi-Fi:** pick the phone, type the 6-digit code, and tap **Connect Wi-Fi**.
4. On Windows, open Teams or the Camera app and choose **SpareCam**. Windows appends “Windows Virtual Camera” to the name. The camera exists only while the desktop app is running.
5. On Mac, set `DEVELOPMENT_TEAM` in `macos/SpareCam.xcodeproj` to your Team ID, build, copy SpareCam.app to `/Applications`, and tap **Enable system camera**. Approve it in System Settings. Teams, FaceTime, and Photo Booth can then select SpareCam.

Lens, rotation, light, zoom, exposure, white balance, resolution, frame rate, JPEG quality, and buffer mode can be changed on either side. The back camera light is the LED. The front camera light turns the dark edges of the camera screen white. **Latency** is 480p at 15 fps. **Balanced** is 720p at 24 fps. **Quality** is 1080p at 30 fps. All three keep only the newest frame. Pick **smooth** under buffer if Wi-Fi stalls.

The phone microphone is always streamed. Windows and macOS cannot create a new microphone from an ordinary app, so Teams will not list a “SpareCam Microphone” by itself. Install [VB-CABLE](https://vb-audio.com/Cable/) or VoiceMeeter on Windows, or [BlackHole](https://github.com/ExistentialAudio/BlackHole) on Mac, then turn on the virtual-cable switch. In Teams, select that cable’s recording device (on Windows that is usually **CABLE Output**).

## Build

Protocol checks, from the repo root:

```bash
python3 protocol/tools/check_golden.py
```

Android, with `ANDROID_HOME` set:

```bash
cd android
./gradlew :app:testDebugUnitTest :app:assembleDebug
```

The debug APK is `android/app/build/outputs/apk/debug/app-debug.apk`.

Windows, from a Visual Studio x64 developer prompt. .NET 8 SDK:

```bat
dotnet test windows\src\SpareCam.Protocol.Tests\SpareCam.Protocol.Tests.csproj
cmake -S windows\src\SpareCam.Source -B windows\src\SpareCam.Source\build -A x64
cmake --build windows\src\SpareCam.Source\build --config Release
dotnet build windows\src\SpareCam.App\SpareCam.App.csproj -c Release
copy windows\src\SpareCam.Source\build\Release\SpareCam.Source.dll windows\src\SpareCam.App\bin\Release\net8.0-windows\
```

Run `SpareCam.exe`. If Teams does not list the camera, run it once as administrator so the COM source is registered for every user on the machine.

Mac:

```bash
swiftc macos/Shared/Protocol.swift protocol/tools/CheckMain.swift -o /tmp/sparecam-check
/tmp/sparecam-check protocol/fixtures/golden.bin
xcodebuild -project macos/SpareCam.xcodeproj -scheme SpareCam -destination 'platform=macOS' DEVELOPMENT_TEAM=YOURTEAMID build
```

`CODE_SIGNING_ALLOWED=NO` compiles the project on CI. That build does not install a camera other apps can select.

## Wire protocol

The phone listens on TCP port 4747 and announces itself with a UDP beacon on port 4748. Frames are JPEG. Audio is 48 kHz mono PCM. The byte layout, pairing, and the golden fixture are in [protocol/PROTOCOL.md](protocol/PROTOCOL.md).

## Limits

Windows builds need a Windows machine with the .NET 8 SDK. The Mac camera extension needs a paid Apple Developer team and `xcodebuild`. Protocol checks and the Android APK build on macOS or Linux. GitHub Actions covers the cross-platform CI builds.
