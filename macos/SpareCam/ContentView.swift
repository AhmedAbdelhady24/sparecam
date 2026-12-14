import SwiftUI

// Cursor-like chrome: black, dark grey, white, soft blur on cards.
private enum Chrome {
    static let ink = Color(red: 20.0 / 255, green: 20.0 / 255, blue: 20.0 / 255)
    static let card = Color(red: 28.0 / 255, green: 28.0 / 255, blue: 28.0 / 255).opacity(0.72)
    static let foam = Color.white
    static let muted = Color(red: 139.0 / 255, green: 139.0 / 255, blue: 139.0 / 255)
    static let accent = Color.white
    static let onAccent = Color(red: 10.0 / 255, green: 10.0 / 255, blue: 10.0 / 255)
}

private struct ChromeButtonStyle: ButtonStyle {
    func makeBody(configuration: Configuration) -> some View {
        configuration.label
            .font(.body.weight(.semibold))
            .foregroundStyle(Chrome.onAccent)
            .padding(.horizontal, 16)
            .padding(.vertical, 8)
            .background(
                Chrome.accent.opacity(configuration.isPressed ? 0.82 : 1),
                in: RoundedRectangle(cornerRadius: 12, style: .continuous)
            )
    }
}

struct ContentView: View {
    @StateObject private var session = PhoneSession()
    @StateObject private var activator = ExtensionActivator()
    @State private var address = ""
    @State private var pairing = ""
    @State private var control = ControlState()
    @State private var applyingRemote = false
    @State private var monitor = true
    @State private var cable = false
    @State private var cableHint = "A selectable microphone needs BlackHole. SpareCam does not install a kernel audio driver."
    @State private var side = "Connect"
    @State private var link = "USB"

    var body: some View {
        HStack(alignment: .top, spacing: 20) {
            VStack(alignment: .leading, spacing: 16) {
                Text("SpareCam")
                    .font(.system(size: 40, weight: .semibold))
                Text("Your Android phone, as a camera Teams and Photo Booth can select.")
                    .foregroundStyle(Chrome.muted)
                preview
                Text(activator.message)
                    .font(.callout)
                    .foregroundStyle(Chrome.muted)
                Button("Enable system camera") { activator.activate() }
                    .buttonStyle(ChromeButtonStyle())
            }
            .frame(maxWidth: .infinity, alignment: .leading)
            ScrollView {
                VStack(alignment: .leading, spacing: 16) {
                    Picker("Section", selection: $side) {
                        Text("Connect").tag("Connect")
                        Text("Camera").tag("Camera")
                        Text("Stream").tag("Stream")
                    }
                    .pickerStyle(.segmented)
                    switch side {
                    case "Camera":
                        cameraCard
                    case "Stream":
                        streamCard
                    default:
                        connection
                    }
                }
            }
            .frame(width: 360)
            .onChange(of: monitor) { _, _ in routeAudio() }
            .onChange(of: cable) { _, _ in routeAudio() }
        }
        .padding(24)
        .frame(minWidth: 920, minHeight: 680)
        .background(Chrome.ink)
        .foregroundStyle(Chrome.foam)
        .preferredColorScheme(.dark)
        .onAppear {
            session.startDiscovery()
            if CommandLine.arguments.contains("--usb") {
                session.connectUsb()
            }
        }
        .onChange(of: session.status) { _, text in
            guard CommandLine.arguments.contains("--usb") else { return }
            fputs("STATUS \(text)\n", stderr)
            fflush(stderr)
        }
        .onChange(of: session.remoteControl) { _, next in
            guard let next else { return }
            applyingRemote = true
            control = next
        }
        .onChange(of: control) { _, _ in
            if applyingRemote {
                applyingRemote = false
                return
            }
            push()
        }
        .onChange(of: session.paired) { _, paired in
            if paired {
                routeAudio()
            } else {
                AudioMonitor.shared.stop()
            }
        }
    }

    private var preview: some View {
        ZStack {
            RoundedRectangle(cornerRadius: 28).fill(Color.black)
            if let image = nsImage(session.preview) {
                Image(nsImage: image).resizable().scaledToFit().clipShape(RoundedRectangle(cornerRadius: 28))
            } else {
                Text("The picture shows up here after the phone pairs.")
                    .foregroundStyle(Chrome.muted)
                    .padding()
            }
        }
        .frame(maxWidth: .infinity, minHeight: 420)
    }

    private var connection: some View {
        VStack(alignment: .leading, spacing: 12) {
            Text(session.status)
                .font(.callout.weight(.semibold))
                .foregroundStyle(session.paired ? Chrome.foam : Chrome.muted)
            card {
                Text("Connection").font(.title2.weight(.semibold))
                Text("\(control.facing.capitalized) · \(control.rotation)° · \(control.height >= 1000 ? "1080p" : control.height <= 480 ? "480p" : "720p") · \(control.fps) fps")
                    .font(.callout.monospaced())
                Picker("Link", selection: $link) {
                    Text("USB").tag("USB")
                    Text("Wi-Fi").tag("Wi-Fi")
                }
                .pickerStyle(.segmented)
                .labelsHidden()
                if link == "USB" {
                    Text("Cable and USB debugging. No code.")
                        .font(.callout)
                        .foregroundStyle(Chrome.muted)
                } else {
                    Text("Same network, plus the 6-digit code on the phone.")
                        .font(.callout)
                        .foregroundStyle(Chrome.muted)
                    Picker("Phone", selection: $address) {
                        Text("Type an address").tag("")
                        ForEach(session.phones) { phone in
                            Text(phone.label).tag(phone.address)
                        }
                    }
                    TextField("Address", text: $address)
                        .textFieldStyle(.roundedBorder)
                    TextField("Wi-Fi code", text: $pairing)
                        .textFieldStyle(.roundedBorder)
                        .font(.system(size: 22, design: .monospaced))
                }
                Text(session.latency)
            }
            Button(action: linkAction) {
                Text(linkActionTitle).frame(maxWidth: .infinity)
            }
            .buttonStyle(ChromeButtonStyle())
        }
    }

    private var linkActionTitle: String {
        if session.paired { return "Disconnect" }
        return link == "USB" ? "Connect USB" : "Connect Wi-Fi"
    }

    private func linkAction() {
        if session.paired {
            session.disconnect()
        } else if link == "USB" {
            session.connectUsb()
        } else {
            connect()
        }
    }

    private var cameraCard: some View {
        card {
            Text("Camera").font(.title2.weight(.semibold))
            Picker("Preset", selection: presetBinding) {
                Text("latency").tag("latency")
                Text("balanced").tag("balanced")
                Text("quality").tag("quality")
            }
            Picker("Lens", selection: $control.facing) {
                Text("back").tag("back")
                Text("front").tag("front")
            }
            Toggle("Light", isOn: $control.torch)
            Picker("Rotation", selection: $control.rotation) {
                Text("0°").tag(0)
                Text("90°").tag(90)
                Text("180°").tag(180)
                Text("270°").tag(270)
            }
            Toggle("Microphone", isOn: $control.mic)
            Text("Zoom \(control.zoom, specifier: "%.1f")")
            Slider(value: $control.zoom, in: 1 ... 8, step: 0.1)
            Text("Exposure \(control.ev, specifier: "%.1f")")
            Slider(value: $control.ev, in: -2 ... 2, step: 0.1)
            Picker("White balance", selection: $control.whiteBalance) {
                ForEach(["auto", "daylight", "cloudy", "tungsten", "fluorescent"], id: \.self, content: Text.init)
            }
        }
    }

    private var streamCard: some View {
        card {
            Text("Stream").font(.title2.weight(.semibold))
            Picker("Resolution", selection: resolutionTag) {
                Text("480p").tag("480p")
                Text("720p").tag("720p")
                Text("1080p").tag("1080p")
            }
            Picker("Frames per second", selection: fpsTag) {
                Text("15").tag(15)
                Text("24").tag(24)
                Text("30").tag(30)
            }
            Text("JPEG quality \(control.jpegQuality)")
            Slider(value: qualityBinding, in: 30 ... 90, step: 1)
            Picker("Buffer", selection: $control.buffer) {
                Text("latest").tag("latest")
                Text("smooth").tag("smooth")
            }
            Toggle("Play the phone mic on this Mac", isOn: $monitor)
            Toggle("Send the mic to BlackHole", isOn: $cable)
            Text(cableHint).font(.callout).foregroundStyle(Chrome.muted)
        }
    }

    private var presetBinding: Binding<String> {
        Binding(
            get: { control.preset },
            set: { value in
                control.preset = value
                control.applyPreset()
            }
        )
    }

    private var resolutionTag: Binding<String> {
        Binding(
            get: { control.height >= 1080 ? "1080p" : control.height <= 480 ? "480p" : "720p" },
            set: { value in
                switch value {
                case "480p": control.width = 640; control.height = 480
                case "1080p": control.width = 1920; control.height = 1080
                default: control.width = 1280; control.height = 720
                }
            }
        )
    }

    private var fpsTag: Binding<Int> {
        Binding(get: { control.fps }, set: { control.fps = $0 })
    }

    private var qualityBinding: Binding<Double> {
        Binding(get: { Double(control.jpegQuality) }, set: { control.jpegQuality = Int($0) })
    }

    private func card<Content: View>(@ViewBuilder _ content: () -> Content) -> some View {
        VStack(alignment: .leading, spacing: 10, content: content)
            .padding(18)
            .frame(maxWidth: .infinity, alignment: .leading)
            .background(.ultraThinMaterial, in: RoundedRectangle(cornerRadius: 22, style: .continuous))
            .background(Chrome.card, in: RoundedRectangle(cornerRadius: 22, style: .continuous))
    }

    private func connect() {
        guard !address.trimmingCharacters(in: .whitespaces).isEmpty, pairing.trimmingCharacters(in: .whitespaces).count == 6 else {
            session.status = "Enter the phone’s address and the 6-digit code on its screen."
            return
        }
        session.connect(host: address, pairing: pairing, overUsb: false)
    }

    private func push() {
        guard !applyingRemote, session.paired else { return }
        session.sendControl(control)
    }

    private func routeAudio() {
        guard session.paired else { return }
        if cable {
            if let name = AudioMonitor.shared.cableName() {
                AudioMonitor.shared.start(deviceName: name)
                cableHint = "Phone audio is playing into \(name). In Teams, choose that device as the microphone."
            } else {
                cableHint = "BlackHole is not installed. Install it, then turn this on again."
                AudioMonitor.shared.stop()
            }
        } else if monitor {
            AudioMonitor.shared.start(deviceName: nil)
            cableHint = "You can hear the phone here. Teams will not, until BlackHole is selected."
        } else {
            AudioMonitor.shared.stop()
        }
    }

    private func nsImage(_ data: Data) -> NSImage? {
        data.isEmpty ? nil : NSImage(data: data)
    }
}
