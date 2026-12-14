import SwiftUI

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

    var body: some View {
        HStack(alignment: .top, spacing: 20) {
            VStack(alignment: .leading, spacing: 16) {
                Text("SpareCam")
                    .font(.system(size: 40, weight: .semibold))
                Text("Your Android phone, as a camera Teams and Photo Booth can select.")
                    .foregroundStyle(.secondary)
                preview
                Text(activator.message)
                    .font(.callout)
                    .foregroundStyle(.secondary)
                Button("Enable system camera") { activator.activate() }
                    .buttonStyle(.borderedProminent)
            }
            .frame(maxWidth: .infinity, alignment: .leading)
            ScrollView {
                VStack(alignment: .leading, spacing: 16) {
                    connection
                    controls
                }
            }
            .frame(width: 360)
        }
        .padding(24)
        .frame(minWidth: 920, minHeight: 680)
        .background(Color(red: 0.03, green: 0.07, blue: 0.07))
        .preferredColorScheme(.dark)
        .onAppear { session.startDiscovery() }
        .onChange(of: session.remoteControl) { _, next in
            guard let next else { return }
            applyingRemote = true
            control = next
            applyingRemote = false
        }
        .onChange(of: session.paired) { _, paired in
            if paired {
                session.sendControl(control)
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
                    .foregroundStyle(.secondary)
                    .padding()
            }
        }
        .frame(maxWidth: .infinity, minHeight: 420)
    }

    private var connection: some View {
        card {
            Text("Connection").font(.title2.weight(.semibold))
            Text(session.status).foregroundStyle(.secondary)
            Picker("Phone", selection: $address) {
                Text("Type an address").tag("")
                ForEach(session.phones) { phone in
                    Text(phone.label).tag(phone.address)
                }
            }
            TextField("Address", text: $address)
                .textFieldStyle(.roundedBorder)
            TextField("Pairing code", text: $pairing)
                .textFieldStyle(.roundedBorder)
                .font(.system(size: 22, design: .monospaced))
            HStack {
                Button("Connect") { connect() }.buttonStyle(.borderedProminent)
                Button("USB") { session.connectUsb(pairing: pairing) }
            }
            Button("Disconnect") { session.disconnect() }
            Text(session.latency)
        }
    }

    private var controls: some View {
        card {
            Text("Camera").font(.title2.weight(.semibold))
            Picker("Preset", selection: $control.preset) {
                Text("latency").tag("latency")
                Text("balanced").tag("balanced")
                Text("quality").tag("quality")
            }
            .onChange(of: control.preset) { _, _ in
                guard !applyingRemote else { return }
                control.applyPreset()
                push()
            }
            Picker("Lens", selection: $control.facing) {
                Text("back").tag("back")
                Text("front").tag("front")
            }
            Toggle("Torch", isOn: $control.torch).disabled(control.facing != "back")
            Toggle("Microphone", isOn: $control.mic)
            Text("Zoom \(control.zoom, specifier: "%.1f")")
            Slider(value: $control.zoom, in: 1 ... 8, step: 0.1)
            Text("Exposure \(control.ev, specifier: "%.1f")")
            Slider(value: $control.ev, in: -2 ... 2, step: 0.1)
            Picker("White balance", selection: $control.whiteBalance) {
                ForEach(["auto", "daylight", "cloudy", "tungsten", "fluorescent"], id: \.self, content: Text.init)
            }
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
            Text(cableHint).font(.callout).foregroundStyle(.secondary)
        }
        .onChange(of: control.facing) { _, _ in push() }
        .onChange(of: control.torch) { _, _ in push() }
        .onChange(of: control.mic) { _, _ in push() }
        .onChange(of: control.zoom) { _, _ in push() }
        .onChange(of: control.ev) { _, _ in push() }
        .onChange(of: control.whiteBalance) { _, _ in push() }
        .onChange(of: control.buffer) { _, _ in push() }
        .onChange(of: control.fps) { _, _ in push() }
        .onChange(of: control.jpegQuality) { _, _ in push() }
        .onChange(of: control.width) { _, _ in push() }
        .onChange(of: monitor) { _, _ in routeAudio() }
        .onChange(of: cable) { _, _ in routeAudio() }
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
                push()
            }
        )
    }

    private var fpsTag: Binding<Int> {
        Binding(get: { control.fps }, set: { control.fps = $0; push() })
    }

    private var qualityBinding: Binding<Double> {
        Binding(get: { Double(control.jpegQuality) }, set: { control.jpegQuality = Int($0) })
    }

    private func card<Content: View>(@ViewBuilder _ content: () -> Content) -> some View {
        VStack(alignment: .leading, spacing: 10, content: content)
            .padding(18)
            .frame(maxWidth: .infinity, alignment: .leading)
            .background(Color(red: 0.07, green: 0.13, blue: 0.12), in: RoundedRectangle(cornerRadius: 22))
    }

    private func connect() {
        guard !address.trimmingCharacters(in: .whitespaces).isEmpty, pairing.trimmingCharacters(in: .whitespaces).count == 6 else {
            session.status = "Enter the phone’s address and the 6-digit code on its screen."
            return
        }
        session.connect(host: address, pairing: pairing)
    }

    private func push() {
        guard !applyingRemote, session.paired else { return }
        if control.facing != "back" { control.torch = false }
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
