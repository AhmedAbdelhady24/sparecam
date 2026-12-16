import SwiftUI

// Cursor-like chrome: black, dark grey, white. No system blue accents.
private enum Chrome {
    static let ink = Color(red: 0.05, green: 0.05, blue: 0.05)
    static let panel = Color(red: 0.09, green: 0.09, blue: 0.09)
    static let raised = Color(red: 0.16, green: 0.16, blue: 0.16)
    static let field = Color(red: 0.09, green: 0.09, blue: 0.09)
    static let fieldHover = Color(red: 0.13, green: 0.13, blue: 0.13)
    static let hairline = Color.white.opacity(0.10)
    static let foam = Color.white
    static let muted = Color(red: 0.55, green: 0.55, blue: 0.55)
    static let soft = Color.white.opacity(0.72)
    static let onAccent = Color(red: 0.04, green: 0.04, blue: 0.04)
    static let track = Color(red: 0.18, green: 0.18, blue: 0.18)
    static let switchOff = Color(red: 0.23, green: 0.23, blue: 0.23)
}

private struct ChromeButtonStyle: ButtonStyle {
    func makeBody(configuration: Configuration) -> some View {
        configuration.label
            .font(.system(size: 13, weight: .semibold))
            .foregroundStyle(Chrome.onAccent)
            .padding(.horizontal, 14)
            .padding(.vertical, 9)
            .frame(maxWidth: .infinity)
            .background(
                Chrome.foam.opacity(configuration.isPressed ? 0.78 : 1),
                in: RoundedRectangle(cornerRadius: 10, style: .continuous)
            )
            .shadow(color: .black.opacity(0.35), radius: configuration.isPressed ? 2 : 10, y: configuration.isPressed ? 1 : 4)
    }
}

private struct GhostButtonStyle: ButtonStyle {
    func makeBody(configuration: Configuration) -> some View {
        configuration.label
            .font(.system(size: 13, weight: .medium))
            .foregroundStyle(Chrome.foam)
            .padding(.horizontal, 14)
            .padding(.vertical, 9)
            .background(
                Chrome.raised.opacity(configuration.isPressed ? 0.7 : 1),
                in: RoundedRectangle(cornerRadius: 10, style: .continuous)
            )
            .overlay(
                RoundedRectangle(cornerRadius: 10, style: .continuous)
                    .strokeBorder(Chrome.hairline, lineWidth: 1)
            )
    }
}

/// White / grey segment control — never uses the system blue tint.
private struct ChromeSegment<T: Hashable>: View {
    let options: [(T, String)]
    @Binding var selection: T

    var body: some View {
        HStack(spacing: 4) {
            ForEach(options, id: \.0) { value, title in
                let on = selection == value
                Button {
                    selection = value
                } label: {
                    Text(title)
                        .font(.system(size: 12, weight: on ? .semibold : .medium))
                        .foregroundStyle(on ? Chrome.onAccent : Chrome.soft)
                        .frame(maxWidth: .infinity)
                        .padding(.vertical, 7)
                        .background(
                            RoundedRectangle(cornerRadius: 8, style: .continuous)
                                .fill(on ? Chrome.foam : Color.clear)
                                .shadow(color: .black.opacity(on ? 0.25 : 0), radius: 6, y: 2)
                        )
                        // Plain buttons only hit opaque text unless the full chip is shaped.
                        .contentShape(RoundedRectangle(cornerRadius: 8, style: .continuous))
                }
                .buttonStyle(.plain)
            }
        }
        .padding(3)
        .background(
            RoundedRectangle(cornerRadius: 10, style: .continuous)
                .fill(Chrome.panel.opacity(0.9))
        )
        .overlay(
            RoundedRectangle(cornerRadius: 10, style: .continuous)
                .strokeBorder(Chrome.hairline, lineWidth: 1)
        )
    }
}

/// Dark filled menu field with chevron — matches Windows ComboBox chrome.
private struct ChromeMenu<Selection: Hashable, Content: View>: View {
    @Binding var selection: Selection
    @ViewBuilder var content: () -> Content
    @State private var hovering = false

    var body: some View {
        Picker("", selection: $selection, content: content)
            .labelsHidden()
            .pickerStyle(.menu)
            // Force light selected value on dark field (system menu can paint near-black otherwise).
            .foregroundStyle(Chrome.foam)
            .tint(Chrome.foam)
            .colorScheme(.dark)
            .padding(.horizontal, 10)
            .padding(.vertical, 8)
            .frame(maxWidth: .infinity, alignment: .leading)
            .background(
                RoundedRectangle(cornerRadius: 10, style: .continuous)
                    .fill(hovering ? Chrome.fieldHover : Chrome.field)
            )
            .overlay(
                RoundedRectangle(cornerRadius: 10, style: .continuous)
                    .strokeBorder(hovering ? Chrome.foam.opacity(0.28) : Chrome.hairline, lineWidth: 1)
            )
            .onHover { hovering = $0 }
    }
}

/// Toggle switch in the black / white palette (no system tint).
private struct ChromeToggle: View {
    let title: String
    @Binding var isOn: Bool
    @State private var hovering = false

    var body: some View {
        Button {
            isOn.toggle()
        } label: {
            HStack(spacing: 12) {
                Text(title)
                    .font(.system(size: 13, weight: .medium))
                    .foregroundStyle(Chrome.foam)
                    .frame(maxWidth: .infinity, alignment: .leading)
                ZStack(alignment: isOn ? .trailing : .leading) {
                    Capsule()
                        .fill(isOn ? Chrome.foam : Chrome.switchOff)
                        .overlay(
                            Capsule()
                                .strokeBorder(isOn ? Chrome.foam : Chrome.hairline, lineWidth: 1)
                        )
                    Circle()
                        .fill(isOn ? Chrome.onAccent : Chrome.foam)
                        .padding(3)
                }
                .frame(width: 44, height: 26)
                .opacity(hovering ? 0.92 : 1)
            }
            .contentShape(Rectangle())
        }
        .buttonStyle(.plain)
        .onHover { hovering = $0 }
        .padding(.top, 4)
    }
}

/// Slider with a right-aligned value readout.
private struct ChromeSlider: View {
    let title: String
    let valueText: String
    @Binding var value: Double
    let range: ClosedRange<Double>
    let step: Double

    var body: some View {
        VStack(alignment: .leading, spacing: 6) {
            HStack {
                Text(title)
                    .font(.system(size: 11, weight: .medium))
                    .foregroundStyle(Chrome.muted)
                Spacer()
                Text(valueText)
                    .font(.system(size: 12, weight: .semibold, design: .rounded))
                    .foregroundStyle(Chrome.foam)
                    .monospacedDigit()
            }
            Slider(value: $value, in: range, step: step)
                .tint(Chrome.foam)
                .controlSize(.regular)
        }
        .padding(.top, 4)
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
        HStack(alignment: .top, spacing: 22) {
            leftColumn
            rightColumn
        }
        .padding(22)
        .frame(minWidth: 960, minHeight: 700)
        .background {
            ZStack {
                Chrome.ink
                RadialGradient(
                    colors: [Color.white.opacity(0.05), .clear],
                    center: .topLeading,
                    startRadius: 40,
                    endRadius: 520
                )
            }
            .ignoresSafeArea()
        }
        .foregroundStyle(Chrome.foam)
        .preferredColorScheme(.dark)
        .tint(Chrome.foam)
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
                // Re-push local UI state after a drop so mirror / stream settings match again.
                push()
                routeAudio()
            } else if !session.wantsLink {
                AudioMonitor.shared.stop()
            }
        }
        .onChange(of: monitor) { _, _ in routeAudio() }
        .onChange(of: cable) { _, _ in routeAudio() }
    }

    private var leftColumn: some View {
        VStack(alignment: .leading, spacing: 14) {
            Text("SpareCam")
                .font(.system(size: 28, weight: .semibold, design: .rounded))
                .tracking(-0.6)
            Text("Your Android phone, as a camera Teams and Photo Booth can select.")
                .font(.system(size: 13))
                .foregroundStyle(Chrome.muted)
                .fixedSize(horizontal: false, vertical: true)
            preview
            Text(activator.message)
                .font(.system(size: 12))
                .foregroundStyle(Chrome.muted)
            Button("Enable system camera") { activator.activate() }
                .buttonStyle(GhostButtonStyle())
        }
        .frame(maxWidth: .infinity, alignment: .leading)
    }

    private var rightColumn: some View {
        VStack(alignment: .leading, spacing: 14) {
            ChromeSegment(
                options: [("Connect", "Connect"), ("Camera", "Camera"), ("Stream", "Stream")],
                selection: $side
            )
            ScrollView {
                Group {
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
        }
        .frame(width: 352)
    }

    private var preview: some View {
        ZStack {
            RoundedRectangle(cornerRadius: 20, style: .continuous)
                .fill(Color.black.opacity(0.55))
            if let image = nsImage(session.preview) {
                Image(nsImage: image)
                    .resizable()
                    .scaledToFit()
                    .clipShape(RoundedRectangle(cornerRadius: 20, style: .continuous))
            } else {
                Text("The picture shows up here after the phone pairs.")
                    .font(.system(size: 13))
                    .foregroundStyle(Chrome.muted)
                    .padding()
            }
        }
        .overlay(
            RoundedRectangle(cornerRadius: 20, style: .continuous)
                .strokeBorder(Chrome.hairline, lineWidth: 1)
        )
        .shadow(color: .black.opacity(0.45), radius: 24, y: 12)
        .frame(maxWidth: .infinity, minHeight: 420)
    }

    private var connection: some View {
        VStack(alignment: .leading, spacing: 12) {
            Text(session.status)
                .font(.system(size: 12, weight: .semibold))
                .foregroundStyle(
                    session.paired || session.status.hasPrefix("Reconnecting")
                        ? Chrome.foam
                        : Chrome.muted
                )
            card {
                Text("Connection")
                    .font(.system(size: 15, weight: .semibold))
                Text("\(control.facing.capitalized) · \(control.rotation)° · \(control.height >= 1000 ? "1080p" : control.height <= 480 ? "480p" : "720p") · \(control.fps) fps")
                    .font(.system(size: 12, design: .monospaced))
                    .foregroundStyle(Chrome.soft)
                ChromeSegment(
                    options: [("USB", "USB"), ("Wi-Fi", "Wi-Fi")],
                    selection: $link
                )
                if link == "USB" {
                    Text("Cable and USB debugging. No code.")
                        .font(.system(size: 12))
                        .foregroundStyle(Chrome.muted)
                } else {
                    Text("Same network, plus the 6-digit code on the phone.")
                        .font(.system(size: 12))
                        .foregroundStyle(Chrome.muted)
                    labeled("Phone") {
                        ChromeMenu(selection: $address) {
                            Text("Type an address").tag("")
                            ForEach(session.phones) { phone in
                                Text(phone.label).tag(phone.address)
                            }
                        }
                    }
                    labeled("Address") {
                        chromeField("Address", text: $address)
                    }
                    labeled("Wi-Fi code") {
                        chromeField("Wi-Fi code", text: $pairing, mono: true)
                    }
                }
                Text(session.latency)
                    .font(.system(size: 11, design: .monospaced))
                    .foregroundStyle(Chrome.muted)
            }
            Button(action: linkAction) {
                Text(linkActionTitle)
            }
            .buttonStyle(ChromeButtonStyle())
        }
    }

    private var linkActionTitle: String {
        if session.paired || session.wantsLink { return "Disconnect" }
        return link == "USB" ? "Connect USB" : "Connect Wi-Fi"
    }

    private func linkAction() {
        if session.paired || session.wantsLink {
            session.disconnect()
        } else if link == "USB" {
            session.connectUsb()
        } else {
            connect()
        }
    }

    private var cameraCard: some View {
        card {
            Text("Camera")
                .font(.system(size: 15, weight: .semibold))
            labeled("Preset") {
                ChromeMenu(selection: presetBinding) {
                    Text("latency").tag("latency")
                    Text("balanced").tag("balanced")
                    Text("quality").tag("quality")
                }
            }
            labeled("Lens") {
                ChromeMenu(selection: facingBinding) {
                    Text("back").tag("back")
                    Text("front").tag("front")
                }
            }
            ChromeToggle(title: "Light", isOn: $control.torch)
            ChromeToggle(title: "Mirror", isOn: $control.mirror)
            ChromeToggle(title: "Desk View", isOn: $control.deskView)
            if control.deskFallback {
                Text("No ultra-wide — using main camera")
                    .font(.system(size: 12))
                    .foregroundStyle(Chrome.soft)
            }
            labeled("Rotation") {
                ChromeMenu(selection: $control.rotation) {
                    Text("0°").tag(0)
                    Text("90°").tag(90)
                    Text("180°").tag(180)
                    Text("270°").tag(270)
                }
            }
            ChromeToggle(title: "Microphone", isOn: $control.mic)
            ChromeSlider(
                title: "Zoom",
                valueText: String(format: "%.1f", control.zoom),
                value: $control.zoom,
                range: 1 ... 8,
                step: 0.1
            )
            ChromeSlider(
                title: "Exposure",
                valueText: String(format: "%.1f", control.ev),
                value: $control.ev,
                range: -2 ... 2,
                step: 0.1
            )
            labeled("White balance") {
                ChromeMenu(selection: $control.whiteBalance) {
                    ForEach(["auto", "daylight", "cloudy", "tungsten", "fluorescent"], id: \.self, content: Text.init)
                }
            }
        }
    }

    private var streamCard: some View {
        card {
            Text("Stream")
                .font(.system(size: 15, weight: .semibold))
            labeled("Resolution") {
                ChromeMenu(selection: resolutionTag) {
                    Text("480p").tag("480p")
                    Text("720p").tag("720p")
                    Text("1080p").tag("1080p")
                }
            }
            labeled("Frames per second") {
                ChromeMenu(selection: fpsTag) {
                    Text("15").tag(15)
                    Text("24").tag(24)
                    Text("30").tag(30)
                }
            }
            ChromeSlider(
                title: "JPEG quality",
                valueText: "\(control.jpegQuality)",
                value: qualityBinding,
                range: 30 ... 90,
                step: 1
            )
            labeled("Buffer") {
                ChromeMenu(selection: $control.buffer) {
                    Text("latest").tag("latest")
                    Text("smooth").tag("smooth")
                }
            }
            ChromeToggle(title: "Play the phone mic on this Mac", isOn: $monitor)
            ChromeToggle(title: "Send the mic to BlackHole", isOn: $cable)
            Text(cableHint)
                .font(.system(size: 12))
                .foregroundStyle(Chrome.muted)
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

    /// Front defaults mirrored; back defaults off. Manual Mirror wins until the lens changes.
    private var facingBinding: Binding<String> {
        Binding(
            get: { control.facing },
            set: { value in
                guard value != control.facing else { return }
                control.facing = value
                control.mirror = ControlState.defaultMirror(for: value)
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
        VStack(alignment: .leading, spacing: 12, content: content)
            .padding(16)
            .frame(maxWidth: .infinity, alignment: .leading)
            .background {
                ZStack {
                    RoundedRectangle(cornerRadius: 16, style: .continuous)
                        .fill(.ultraThinMaterial)
                    RoundedRectangle(cornerRadius: 16, style: .continuous)
                        .fill(Chrome.panel.opacity(0.55))
                }
            }
            .overlay(
                RoundedRectangle(cornerRadius: 16, style: .continuous)
                    .strokeBorder(Chrome.hairline, lineWidth: 1)
            )
            .shadow(color: .black.opacity(0.35), radius: 18, y: 8)
    }

    private func labeled<Content: View>(_ title: String, @ViewBuilder content: () -> Content) -> some View {
        VStack(alignment: .leading, spacing: 6) {
            Text(title)
                .font(.system(size: 11, weight: .medium))
                .foregroundStyle(Chrome.muted)
            content()
        }
    }

    private func chromeField(_ title: String, text: Binding<String>, mono: Bool = false) -> some View {
        ChromeTextField(title: title, text: text, mono: mono)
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

private struct ChromeTextField: View {
    let title: String
    @Binding var text: String
    var mono: Bool = false
    @FocusState private var focused: Bool
    @State private var hovering = false

    var body: some View {
        TextField(title, text: $text)
            .textFieldStyle(.plain)
            .font(mono ? .system(size: 18, weight: .medium, design: .monospaced) : .system(size: 13))
            .foregroundStyle(Chrome.foam)
            .tint(Chrome.foam)
            .colorScheme(.dark)
            .padding(.horizontal, 12)
            .padding(.vertical, 10)
            .focused($focused)
            .background(
                RoundedRectangle(cornerRadius: 10, style: .continuous)
                    .fill(focused || hovering ? Chrome.fieldHover : Chrome.field)
            )
            .overlay(
                RoundedRectangle(cornerRadius: 10, style: .continuous)
                    .strokeBorder(
                        focused ? Chrome.foam.opacity(0.55) : hovering ? Chrome.foam.opacity(0.28) : Chrome.hairline,
                        lineWidth: 1
                    )
            )
            .onHover { hovering = $0 }
    }
}
