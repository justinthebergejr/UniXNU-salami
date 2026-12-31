// SPDX-License-Identifier: BSD-2-Clause-Patent
// Salami Test: one app that tries the port's hardware and system features and writes what it saw to Documents/report.txt.
// Built and signed by testapp/build.sh.
import AVFoundation
import AVKit
import CoreBluetooth
import CoreHaptics
import CoreMotion
import Metal
import Network
import PhotosUI
import Security
import SwiftUI
import UniformTypeIdentifiers

@main struct SalamiTestApp: App {
    var body: some Scene { WindowGroup { Home().task { checkWaiting() } } }
}

// MARK: - Results

enum Outcome: String { case pass = "PASS", fail = "FAIL", info = "INFO" }

@MainActor final class Log: ObservableObject {
    static let shared = Log()
    struct Row: Identifiable { let id = UUID(); let name: String; let outcome: Outcome; let detail: String }
    @Published var rows: [Row] = []
    private let url = FileManager.default.urls(for: .documentDirectory, in: .userDomainMask)[0].appendingPathComponent("report.txt")

    init() { append("==== opened \(Date().formatted(.iso8601)) iOS \(UIDevice.current.systemVersion)") }

    // One row per name on screen (the newest result); every result goes to the file.
    func add(_ name: String, _ outcome: Outcome, _ detail: String) {
        rows.removeAll { $0.name == name }
        rows.append(Row(name: name, outcome: outcome, detail: detail))
        append("\(Date().formatted(date: .omitted, time: .standard)) \(outcome.rawValue) \(name): \(detail)")
    }

    // Written before a test that may crash the app or the phone, so the report still says where it happened.
    func append(_ line: String) {
        NSLog("[SalamiTest] %@", line)
        guard let data = (line + "\n").data(using: .utf8) else { return }
        if let file = try? FileHandle(forWritingTo: url) {
            defer { try? file.close() }
            _ = try? file.seekToEnd()
            try? file.write(contentsOf: data)
            try? file.synchronize()
        } else {
            try? data.write(to: url)
        }
    }
}

// Waits on the uptime clock. Task.sleep(for:) counts on the clock that keeps running in sleep, and on the phone the pages that waited with
// it never went on (2026-12-30); checkWaiting() finds out whether that clock is the reason.
func pause(_ seconds: Double) async {
    await withCheckedContinuation { done in DispatchQueue.main.asyncAfter(deadline: .now() + seconds) { done.resume() } }
}

@MainActor func checkWaiting() {
    var took: [String: Double] = [:]
    let began = CACurrentMediaTime(), continuous = mach_continuous_time(), absolute = mach_absolute_time()
    Task { try? await Task.sleep(for: .milliseconds(500)); took["Swift, continuous clock"] = CACurrentMediaTime() - began }
    Task { try? await Task.sleep(for: .milliseconds(500), clock: .suspending); took["Swift, uptime clock"] = CACurrentMediaTime() - began }
    Task { try? await Task.sleep(nanoseconds: 500_000_000); took["Swift, nanoseconds"] = CACurrentMediaTime() - began }
    DispatchQueue.main.asyncAfter(wallDeadline: .now() + 0.5) { took["wall clock"] = CACurrentMediaTime() - began }
    DispatchQueue.main.asyncAfter(deadline: .now() + 4) {
        let names = ["Swift, continuous clock", "Swift, uptime clock", "Swift, nanoseconds", "wall clock"]
        let text = names.map { "\($0) " + (took[$0].map { String(format: "%.2f s", $0) } ?? "never") }.joined(separator: "; ")
        let ahead = Double(mach_continuous_time() - continuous) / Double(max(1, mach_absolute_time() - absolute))
        Log.shared.add("Waiting half a second", names.allSatisfy { (took[$0] ?? 9) < 1 } ? .pass : .fail,
                       text + String(format: "; continuous clock runs at %.3f, offset %lld", ahead, Int64(bitPattern: continuous &- absolute)))
    }
}

// MARK: - Home

struct Home: View {
    @StateObject private var log = Log.shared
    @State private var running = false

    var body: some View {
        NavigationStack {
            List {
                Section {
                    Button(running ? "Running…" : "Run automatic checks") {
                        running = true
                        Task { await AutoChecks.run(); running = false }
                    }
                    .disabled(running)
                } footer: { Text("About 25 seconds. Then try the tests below and answer Yes or No in each.") }
                Section("Tests") {
                    NavigationLink("Microphone") { MicTest() }
                    NavigationLink("Sound and headphones") { SoundTest() }
                    NavigationLink("Bluetooth scan") { BluetoothTest() }
                    NavigationLink("Vibration") { HapticTest() }
                    NavigationLink("Motion, light and rotation") { SensorTest() }
                    NavigationLink("Video") { VideoTest() }
                    NavigationLink("Smoothness") { SmoothTest() }
                    NavigationLink("Flashlight") { TorchTest() }
                    NavigationLink("Files, photos and keyboard") { PickerTest() }
                }
                Section("Results") {
                    if log.rows.isEmpty { Text("Nothing yet").foregroundStyle(.secondary) }
                    ForEach(log.rows) { row in
                        VStack(alignment: .leading, spacing: 2) {
                            HStack {
                                Text(row.name)
                                Spacer()
                                Text(row.outcome.rawValue).bold()
                                    .foregroundStyle(row.outcome == .pass ? .green : row.outcome == .fail ? .red : .secondary)
                            }
                            Text(row.detail).font(.footnote).foregroundStyle(.secondary)
                        }
                    }
                }
            }
            .navigationTitle("Salami Test")
        }
    }
}

// The question under a manual test.
struct Verdict: View {
    let name: String
    let question: String
    @State private var answer = ""
    var body: some View {
        Section(question) {
            HStack {
                Button("Yes") { set(true) }.buttonStyle(.borderedProminent).tint(.green)
                Button("No") { set(false) }.buttonStyle(.borderedProminent).tint(.red)
                Spacer()
                Text(answer).foregroundStyle(.secondary)
            }
        }
    }
    private func set(_ yes: Bool) {
        answer = yes ? "Yes" : "No"
        Log.shared.add(name, yes ? .pass : .fail, "\(question) \(answer)")
    }
}

// MARK: - Automatic checks

@MainActor enum AutoChecks {
    static func run() async {
        let log = Log.shared
        log.append("-- automatic checks")
        device()
        gpu()
        keychain()
        storage()
        disks()
        await network()
        await camera()
        log.append("-- automatic checks done")
    }

    static func text(_ name: String) -> String {
        var size = 0
        guard sysctlbyname(name, nil, &size, nil, 0) == 0, size > 1 else { return "" }
        var bytes = [CChar](repeating: 0, count: size)
        guard sysctlbyname(name, &bytes, &size, nil, 0) == 0 else { return "" }
        return String(cString: bytes)
    }

    static func device() {
        let info = ProcessInfo.processInfo, log = Log.shared
        let gib = Double(info.physicalMemory) / 1_073_741_824
        // iOS answers a huge number for an app without a limit.
        let free = Double(os_proc_available_memory()) / 1_073_741_824
        log.add("Memory", .info, String(format: "%.1f GB for iOS, %d cores, ", gib, info.activeProcessorCount)
                + (free > gib ? "no limit for this app" : String(format: "%.1f GB free for this app", free)))
        let heat = ["normal", "warm", "hot", "critical"][min(info.thermalState.rawValue, 3)]
        log.add("Heat", info.thermalState.rawValue < 2 ? .pass : .fail, "\(heat), up \(Int(info.systemUptime / 60)) min")
        UIDevice.current.isBatteryMonitoringEnabled = true
        let level = UIDevice.current.batteryLevel, state = ["unknown", "on battery", "charging", "full"][min(UIDevice.current.batteryState.rawValue, 3)]
        log.add("Battery", level < 0 ? .fail : .pass, level < 0 ? "not reported" : "\(Int(level * 100))%, \(state)")
        log.add("Kernel", .info, text("kern.version").components(separatedBy: ":").first ?? "")
        let arguments = text("kern.bootargs")
        if !arguments.isEmpty { log.append("boot line: \(arguments)") }
    }

    static func gpu() {
        guard let device = MTLCreateSystemDefaultDevice(), let queue = device.makeCommandQueue() else {
            Log.shared.add("Graphics", .fail, "no Metal device")
            return
        }
        let source = "kernel void twice(device uint *v [[buffer(0)]], uint i [[thread_position_in_grid]]) { v[i] = v[i] * 2 + 1; }"
        do {
            let library = try device.makeLibrary(source: "#include <metal_stdlib>\nusing namespace metal;\n" + source, options: nil)
            let pipeline = try device.makeComputePipelineState(function: library.makeFunction(name: "twice")!)
            let count = 65536
            let buffer = device.makeBuffer(length: count * 4, options: .storageModeShared)!
            let values = buffer.contents().bindMemory(to: UInt32.self, capacity: count)
            for i in 0..<count { values[i] = UInt32(i) }
            let commands = queue.makeCommandBuffer()!, encoder = commands.makeComputeCommandEncoder()!
            encoder.setComputePipelineState(pipeline)
            encoder.setBuffer(buffer, offset: 0, index: 0)
            encoder.dispatchThreads(MTLSize(width: count, height: 1, depth: 1), threadsPerThreadgroup: MTLSize(width: 64, height: 1, depth: 1))
            encoder.endEncoding()
            commands.commit()
            commands.waitUntilCompleted()
            let wrong = (0..<count).filter { values[$0] != UInt32($0) * 2 + 1 }.count
            Log.shared.add("Graphics", wrong == 0 && commands.error == nil ? .pass : .fail,
                           "\(device.name), \(wrong) of \(count) results wrong\(commands.error.map { ", \($0.localizedDescription)" } ?? "")")
        } catch {
            Log.shared.add("Graphics", .fail, "\(device.name): \(error.localizedDescription)")
        }
    }

    static func keychain() {
        let query: [String: Any] = [kSecClass as String: kSecClassGenericPassword, kSecAttrAccount as String: "salami-test"]
        SecItemDelete(query as CFDictionary)
        let added = SecItemAdd(query.merging([kSecValueData as String: Data("ok".utf8)]) { $1 } as CFDictionary, nil)
        var item: CFTypeRef?
        let read = SecItemCopyMatching(query.merging([kSecReturnData as String: true]) { $1 } as CFDictionary, &item)
        let good = added == errSecSuccess && read == errSecSuccess && (item as? Data) == Data("ok".utf8)
        SecItemDelete(query as CFDictionary)
        Log.shared.add("Saved passwords", good ? .pass : .fail, "write \(added), read \(read)")
    }

    static func storage() {
        let url = FileManager.default.temporaryDirectory.appendingPathComponent("speed.bin")
        defer { try? FileManager.default.removeItem(at: url) }
        let data = Data(repeating: 0xA5, count: 64 << 20), start = Date()
        do {
            try data.write(to: url)
            let wrote = Date().timeIntervalSince(start), same = try Data(contentsOf: url) == data
            let free = try url.resourceValues(forKeys: [.volumeAvailableCapacityKey]).volumeAvailableCapacity ?? 0
            Log.shared.add("Storage", same ? .pass : .fail, String(format: "64 MB written at %.0f MB/s, %.1f GB free", 64 / max(wrote, 0.001),
                                                                    Double(free) / 1_073_741_824))
        } catch { Log.shared.add("Storage", .fail, error.localizedDescription) }
    }

    // The file browser starts from a reference to "/". That needs the disk list to hold the number a file of that disk reports.
    static func disks() {
        var list: UnsafeMutablePointer<statfs>?
        let count = Int(getmntinfo(&list, MNT_NOWAIT))
        var listed: [String: Int32] = [:]
        for i in 0..<count {
            let name = withUnsafeBytes(of: &list![i].f_mntonname) { String(cString: $0.bindMemory(to: CChar.self).baseAddress!) }
            listed[name] = list![i].f_fsid.val.0
        }
        var info = stat()
        let own = lstat("/", &info) == 0 ? Int32(bitPattern: UInt32(truncatingIfNeeded: info.st_dev)) : -1
        let reference = (URL(fileURLWithPath: "/") as NSURL).fileReferenceURL()
        Log.shared.add("Start of the disk", reference == nil ? .fail : .pass,
                       "disk \(own), listed as \(listed["/"].map(String.init) ?? "nothing"), reference \(reference == nil ? "missing" : "made")")
    }

    static func network() async {
        var request = URLRequest(url: URL(string: "https://speed.cloudflare.com/__down?bytes=10000000")!)
        request.timeoutInterval = 15
        let start = Date()
        do {
            let (data, _) = try await URLSession.shared.data(for: request)
            let seconds = Date().timeIntervalSince(start)
            Log.shared.add("Internet", data.count > 1_000_000 ? .pass : .fail,
                           String(format: "%.1f MB at %.0f Mbit/s", Double(data.count) / 1e6, Double(data.count) * 8 / 1e6 / seconds))
        } catch { Log.shared.add("Internet", .fail, error.localizedDescription) }
    }

    static func camera() async {
        let found = AVCaptureDevice.DiscoverySession(deviceTypes: [.builtInWideAngleCamera, .builtInUltraWideCamera, .builtInTelephotoCamera],
                                                     mediaType: .video, position: .unspecified).devices
        Log.shared.add("Cameras", .info, found.isEmpty ? "none (expected for now)" : found.map(\.localizedName).joined(separator: ", "))
    }
}

// MARK: - Microphone

@MainActor final class Recorder: NSObject, ObservableObject, AVAudioPlayerDelegate {
    @Published var level: Float = 0
    @Published var status = "Ready"
    @Published var busy = false
    private var player: AVAudioPlayer?
    private let url = FileManager.default.urls(for: .documentDirectory, in: .userDomainMask)[0].appendingPathComponent("microphone.wav")

    func record() async {
        guard !busy else { return }
        busy = true
        defer { busy = false; level = 0 }
        guard await AVAudioApplication.requestRecordPermission() else { status = "Microphone access is off in Settings"; return }
        Log.shared.append("-- microphone: starting")
        do {
            let session = AVAudioSession.sharedInstance()
            try session.setCategory(.playAndRecord, mode: .default, options: [.defaultToSpeaker])
            try session.setActive(true)
            let settings: [String: Any] = [AVFormatIDKey: kAudioFormatLinearPCM, AVSampleRateKey: 48000, AVNumberOfChannelsKey: 1,
                                           AVLinearPCMBitDepthKey: 16]
            let recorder = try AVAudioRecorder(url: url, settings: settings)
            recorder.isMeteringEnabled = true
            guard recorder.record(forDuration: 5) else {
                Log.shared.add("Microphone signal", .fail, "recording did not start")
                status = "Recording did not start"
                return
            }
            status = "Recording… speak now"
            var loudest: Float = -160
            for _ in 0..<50 {
                await pause(0.1)
                recorder.updateMeters()
                loudest = max(loudest, recorder.peakPower(forChannel: 0))
                level = max(0, (recorder.averagePower(forChannel: 0) + 60) / 60)
            }
            recorder.stop()
            let input = session.currentRoute.inputs.first?.portName ?? "no input"
            Log.shared.add("Microphone signal", loudest > -55 ? .pass : .fail,
                           String(format: "loudest %.0f dB from %@ at %.0f Hz", loudest, input, session.sampleRate))
            play()
        } catch {
            status = error.localizedDescription
            Log.shared.add("Microphone signal", .fail, error.localizedDescription)
        }
    }

    func play() {
        player = try? AVAudioPlayer(contentsOf: url)
        player?.delegate = self
        status = player?.play() == true ? "Playing it back" : "Nothing to play"
    }

    nonisolated func audioPlayerDidFinishPlaying(_ player: AVAudioPlayer, successfully flag: Bool) {
        Task { @MainActor in self.status = "Ready" }
    }
}

struct MicTest: View {
    @StateObject private var recorder = Recorder()
    var body: some View {
        List {
            Section {
                Button("Record 5 seconds, then play it") { Task { await recorder.record() } }.disabled(recorder.busy)
                Button("Play again") { recorder.play() }.disabled(recorder.busy)
                ProgressView(value: min(Double(recorder.level), 1))
                Text(recorder.status).foregroundStyle(.secondary)
            } footer: { Text("Hold the bottom of the phone toward you and talk normally.") }
            Verdict(name: "Microphone", question: "Did you hear yourself clearly?")
        }
        .navigationTitle("Microphone")
    }
}

// MARK: - Sound

@MainActor final class Tone: ObservableObject {
    @Published var route = ""
    private let engine = AVAudioEngine(), node = AVAudioPlayerNode()
    private let format = AVAudioFormat(standardFormatWithSampleRate: 48000, channels: 2)!
    private var watch: NSObjectProtocol?

    init() {
        engine.attach(node)
        engine.connect(node, to: engine.mainMixerNode, format: format)
        watch = NotificationCenter.default.addObserver(forName: AVAudioSession.routeChangeNotification, object: nil, queue: .main) { [weak self] _ in
            Task { @MainActor in self?.refresh() }
        }
    }

    func refresh() {
        route = AVAudioSession.sharedInstance().currentRoute.outputs.map { "\($0.portName) (\($0.portType.rawValue))" }.joined(separator: ", ")
        Log.shared.append("sound route: \(route)")
    }

    func play(left: Bool, right: Bool) {
        do {
            try AVAudioSession.sharedInstance().setCategory(.playback)
            try AVAudioSession.sharedInstance().setActive(true)
            if !engine.isRunning { try engine.start() }
        } catch { Log.shared.add("Sound", .fail, error.localizedDescription); return }
        let frames = 96000
        let buffer = AVAudioPCMBuffer(pcmFormat: format, frameCapacity: AVAudioFrameCount(frames))!
        buffer.frameLength = AVAudioFrameCount(frames)
        for i in 0..<frames {
            let edge = min(1, Float(min(i, frames - i)) / 2400)
            let sample = sinf(2 * .pi * 440 * Float(i) / 48000) * 0.25 * edge
            buffer.floatChannelData![0][i] = left ? sample : 0
            buffer.floatChannelData![1][i] = right ? sample : 0
        }
        node.scheduleBuffer(buffer, at: nil, options: .interrupts)
        node.play()
        refresh()
    }
}

struct RoutePicker: UIViewRepresentable {
    func makeUIView(context: Context) -> AVRoutePickerView { AVRoutePickerView() }
    func updateUIView(_ view: AVRoutePickerView, context: Context) {}
}

struct SoundTest: View {
    @StateObject private var tone = Tone()
    var body: some View {
        List {
            Section {
                Button("Both sides") { tone.play(left: true, right: true) }
                Button("Left only") { tone.play(left: true, right: false) }
                Button("Right only") { tone.play(left: false, right: true) }
                HStack { Text("Choose where it plays"); Spacer(); RoutePicker().frame(width: 44, height: 44) }
                Text("Now: \(tone.route.isEmpty ? "not started" : tone.route)").foregroundStyle(.secondary)
            } footer: { Text("Connect AirPods in Settings first, then come back and play a tone.") }
            Verdict(name: "Speaker", question: "Clean tone from the phone's speakers?")
            Verdict(name: "Bluetooth headphones", question: "Clean tone in the AirPods?")
        }
        .navigationTitle("Sound")
        .onAppear { tone.refresh() }
    }
}

// MARK: - Bluetooth

final class Scanner: NSObject, ObservableObject, CBCentralManagerDelegate {
    @Published var status = "Starting"
    @Published var found: [UUID: (name: String, rssi: Int)] = [:]
    private var central: CBCentralManager?
    private var reported = false

    func start() { if central == nil { central = CBCentralManager(delegate: self, queue: .main) } }
    func stop() { central?.stopScan() }

    func centralManagerDidUpdateState(_ central: CBCentralManager) {
        let names = ["unknown", "resetting", "unsupported", "not allowed", "off", "on"]
        status = names[min(central.state.rawValue, 5)]
        guard central.state == .poweredOn else { return }
        central.scanForPeripherals(withServices: nil, options: [CBCentralManagerScanOptionAllowDuplicatesKey: true])
        DispatchQueue.main.asyncAfter(deadline: .now() + 10) { [weak self] in
            guard let self, !self.reported else { return }
            self.reported = true
            let count = self.found.count
            Task { @MainActor in Log.shared.add("Bluetooth scan", count > 0 ? .pass : .fail, "\(count) devices in 10 s") }
        }
    }

    func centralManager(_ central: CBCentralManager, didDiscover peripheral: CBPeripheral, advertisementData: [String: Any], rssi: NSNumber) {
        found[peripheral.identifier] = (peripheral.name ?? "(no name)", rssi.intValue)
    }
}

struct BluetoothTest: View {
    @StateObject private var scanner = Scanner()
    var body: some View {
        List {
            Section {
                Text("Bluetooth is \(scanner.status)")
                Text("\(scanner.found.count) devices nearby")
            } footer: { Text("Open the AirPods case next to the phone: a connection card should slide up.") }
            Verdict(name: "AirPods card", question: "Did the AirPods card appear?")
            Section("Strongest") {
                ForEach(scanner.found.sorted { $0.value.rssi > $1.value.rssi }.prefix(12), id: \.key) { item in
                    HStack { Text(item.value.name); Spacer(); Text("\(item.value.rssi) dBm").foregroundStyle(.secondary) }
                }
            }
        }
        .navigationTitle("Bluetooth")
        .onAppear { scanner.start() }
        .onDisappear { scanner.stop() }
    }
}

// MARK: - Vibration

struct HapticTest: View {
    @State private var engine: CHHapticEngine?
    @State private var note = ""
    var body: some View {
        List {
            Section {
                Button("Light tap") { UIImpactFeedbackGenerator(style: .light).impactOccurred() }
                Button("Strong tap") { UIImpactFeedbackGenerator(style: .heavy).impactOccurred() }
                Button("Error buzz") { UINotificationFeedbackGenerator().notificationOccurred(.error) }
                Button("Ringtone vibration") { AudioServicesPlaySystemSound(kSystemSoundID_Vibrate) }
                Button("Long pattern") { pattern() }
                Text(note).foregroundStyle(.secondary)
            }
            Verdict(name: "Vibration", question: "Did any of them vibrate?")
        }
        .navigationTitle("Vibration")
        .onAppear {
            let supported = CHHapticEngine.capabilitiesForHardware().supportsHaptics
            note = supported ? "iOS sees a vibration motor" : "iOS sees no vibration motor"
            Log.shared.add("Vibration motor", .info, note)
        }
    }
    private func pattern() {
        do {
            let engine = try CHHapticEngine()
            try engine.start()
            let event = CHHapticEvent(eventType: .hapticContinuous, parameters: [.init(parameterID: .hapticIntensity, value: 0.8)], relativeTime: 0, duration: 1)
            try engine.makePlayer(with: CHHapticPattern(events: [event], parameters: [])).start(atTime: 0)
            self.engine = engine
        } catch { note = error.localizedDescription }
    }
}

// MARK: - Sensors

@MainActor final class Motion: ObservableObject {
    @Published var lines: [String] = []
    private let manager = CMMotionManager()
    private var timer: Timer?
    private var ticks = 0

    func start() {
        Log.shared.append("-- sensors: accel \(manager.isAccelerometerAvailable) gyro \(manager.isGyroAvailable) compass \(manager.isMagnetometerAvailable)")
        if manager.isAccelerometerAvailable { manager.startAccelerometerUpdates() }
        if manager.isGyroAvailable { manager.startGyroUpdates() }
        if manager.isMagnetometerAvailable { manager.startMagnetometerUpdates() }
        UIDevice.current.isProximityMonitoringEnabled = true
        UIDevice.current.beginGeneratingDeviceOrientationNotifications()
        timer = Timer.scheduledTimer(withTimeInterval: 0.2, repeats: true) { [weak self] _ in Task { @MainActor in self?.tick() } }
    }

    func stop() {
        timer?.invalidate()
        manager.stopAccelerometerUpdates()
        manager.stopGyroUpdates()
        manager.stopMagnetometerUpdates()
        UIDevice.current.isProximityMonitoringEnabled = false
    }

    private func tick() {
        let a = manager.accelerometerData?.acceleration, g = manager.gyroData?.rotationRate, m = manager.magnetometerData?.magneticField
        let turned = ["unknown", "upright", "upside down", "left side", "right side", "face up", "face down"]
        lines = [
            a.map { String(format: "Tilt  %.2f  %.2f  %.2f", $0.x, $0.y, $0.z) } ?? "Tilt: no data",
            g.map { String(format: "Turning  %.2f  %.2f  %.2f", $0.x, $0.y, $0.z) } ?? "Turning: no data",
            m.map { String(format: "Compass  %.0f  %.0f  %.0f", $0.x, $0.y, $0.z) } ?? "Compass: no data",
            "Position: \(turned[min(UIDevice.current.orientation.rawValue, 6)])",
            "Near your face: \(UIDevice.current.proximityState ? "yes" : "no")",
            String(format: "Screen brightness: %.0f%%", UIScreen.main.brightness * 100),
        ]
        ticks += 1
        if ticks == 25 { Log.shared.add("Motion sensors", a == nil ? .fail : .pass, lines.joined(separator: "; ")) }
    }
}

struct SensorTest: View {
    @StateObject private var motion = Motion()
    var body: some View {
        List {
            Section { ForEach(motion.lines, id: \.self) { Text($0).monospacedDigit() } }
                footer: { Text("Tilt the phone, cover the top of the screen, then shine a light at it. This port has no motion sensors yet, so \"no data\" is expected.") }
            Verdict(name: "Rotation", question: "Did the screen turn with the phone?")
            Verdict(name: "Auto-brightness", question: "Did the brightness follow the light?")
        }
        .navigationTitle("Sensors")
        .onAppear { motion.start() }
        .onDisappear { motion.stop() }
    }
}

// MARK: - Video

struct VideoTest: View {
    @State private var player = AVPlayer(url: URL(string: "https://devstreaming-cdn.apple.com/videos/streaming/examples/img_bipbop_adv_example_ts/master.m3u8")!)
    var body: some View {
        List {
            Section { VideoPlayer(player: player).frame(height: 230).listRowInsets(EdgeInsets()) }
                footer: { Text("This video is not copy-protected. For protected video, play a music video in Refractify.") }
            Verdict(name: "Plain video", question: "Smooth picture with sound?")
            Verdict(name: "Music video", question: "In Refractify, did the rest of the screen stay visible?")
        }
        .navigationTitle("Video")
        .onAppear {
            // Playback sound, as a video app asks for: the default one is muted by the silent switch.
            let session = AVAudioSession.sharedInstance()
            do { try session.setCategory(.playback, mode: .moviePlayback); try session.setActive(true) }
            catch { Log.shared.append("-- video: sound session failed, \(error.localizedDescription)") }
            Log.shared.append("-- video: starting")
            player.play()
        }
        .onDisappear { player.pause() }
    }
}

// MARK: - Smoothness

// Times the app's own turns. A slow graphics chip or display does not show here; the kernel log's "[cpu pace]" rows count the frames
// that reached the display, and the lines in the report carry the clock (s since the phone started) to match the two.
struct Pace {
    var gaps: [Double] = []   // ms
    func at(_ share: Double) -> Double {
        let sorted = gaps.sorted()
        return sorted.isEmpty ? 0 : sorted[min(sorted.count - 1, Int(share * Double(sorted.count)))]
    }
    var missed: Int { gaps.reduce(0) { $0 + max(0, Int(($1 / 16.667).rounded()) - 1) } }
    var summary: String {
        String(format: "%d turns, usual %.1f ms, 95%% %.1f, 99%% %.1f, longest %.0f, missed %d", gaps.count, at(0.5), at(0.95), at(0.99), gaps.max() ?? 0, missed)
    }
}

@MainActor final class FrameMeter: NSObject, ObservableObject {
    @Published var text = "Measuring…"
    private(set) var pace = Pace()
    var onStep: ((CFTimeInterval) -> Void)?
    private var link: CADisplayLink?
    private var last: CFTimeInterval = 0
    private var shownAt: CFTimeInterval = 0

    func begin() {
        guard link == nil else { return }
        pace = Pace(); last = 0; shownAt = 0
        link = CADisplayLink(target: self, selector: #selector(step))
        link?.add(to: .main, forMode: .common)
    }
    func end() { link?.invalidate(); link = nil; onStep = nil }

    @objc private func step(_ link: CADisplayLink) {
        // The time this turn really came, not the one it was meant for.
        let now = CACurrentMediaTime()
        if last > 0 { pace.gaps.append((now - last) * 1000) }
        last = now
        onStep?(now)
        if now - shownAt >= 1, onStep == nil { shownAt = now; text = pace.summary }
    }
}

enum Bench: String, CaseIterable, Identifiable {
    case list = "Plain list", tiles = "Flat tiles", gradients = "Gradients", symbols = "Symbols", turning = "Turning symbols"
    case shadows = "Shadows", glass = "Glass", all = "Everything", full = "Full screen", finger = "Your finger"
    var id: String { rawValue }
    var seconds: Double { self == .finger ? 15 : 6 }
}

// Finds the scroll view around it, so that a test can scroll by itself, and passes touches on untouched while timing them.
struct ScrollDriver: UIViewRepresentable {
    let found: (UIScrollView) -> Void
    final class Finder: UIView {
        var found: ((UIScrollView) -> Void)?
        override func didMoveToWindow() {
            super.didMoveToWindow()
            guard window != nil else { return }
            var view = superview
            while let at = view, !(at is UIScrollView) { view = at.superview }
            if let scroll = view as? UIScrollView { found?(scroll) }
        }
    }
    func makeUIView(context: Context) -> Finder { let view = Finder(); view.found = found; view.isUserInteractionEnabled = false; return view }
    func updateUIView(_ view: Finder, context: Context) {}
}

final class TouchTimer: UIGestureRecognizer, UIGestureRecognizerDelegate {
    var gaps = Pace()
    private var last: TimeInterval = 0
    override func touchesBegan(_ touches: Set<UITouch>, with event: UIEvent) { last = touches.first?.timestamp ?? 0 }
    override func touchesMoved(_ touches: Set<UITouch>, with event: UIEvent) {
        guard let touch = touches.first else { return }
        for one in event.coalescedTouches(for: touch) ?? [touch] {
            if last > 0, one.timestamp > last { gaps.gaps.append((one.timestamp - last) * 1000) }
            last = one.timestamp
        }
    }
    func gestureRecognizer(_ one: UIGestureRecognizer, shouldRecognizeSimultaneouslyWith other: UIGestureRecognizer) -> Bool { true }
}

struct BenchPage: View {
    let bench: Bench
    let found: (UIScrollView) -> Void
    private func color(_ i: Int) -> Color { Color(hue: Double(i % 40) / 40, saturation: 0.8, brightness: 1) }

    @ViewBuilder private func tile(_ i: Int) -> some View {
        let shape = RoundedRectangle(cornerRadius: 16)
        let fade = LinearGradient(colors: [color(i), .black], startPoint: .top, endPoint: .bottom)
        let star = Image(systemName: "star.fill").foregroundStyle(.white)
        switch bench {
        case .gradients: shape.fill(fade)
        case .symbols: shape.fill(color(i)).overlay(star)
        case .turning: shape.fill(color(i)).overlay(Turning())
        case .shadows: shape.fill(color(i)).shadow(radius: 4)
        case .all: shape.fill(fade).overlay(Turning()).shadow(radius: 4)
        default: shape.fill(color(i))
        }
    }
    struct Turning: View {
        var body: some View {
            TimelineView(.animation) { time in
                Image(systemName: "star.fill").foregroundStyle(.white)
                    .rotationEffect(.degrees(time.date.timeIntervalSinceReferenceDate.truncatingRemainder(dividingBy: 2) * 180))
            }
        }
    }

    var body: some View {
        if bench == .full {
            TimelineView(.animation) { time in
                let t = time.date.timeIntervalSinceReferenceDate
                LinearGradient(colors: [Color(hue: t.truncatingRemainder(dividingBy: 4) / 4, saturation: 0.8, brightness: 1), .black],
                               startPoint: UnitPoint(x: 0.5 + 0.5 * cos(t), y: 0), endPoint: UnitPoint(x: 0.5 - 0.5 * cos(t), y: 1))
            }
            .ignoresSafeArea()
        } else {
            ScrollView {
                ScrollDriver(found: found).frame(height: 1)
                if bench == .list || bench == .finger {
                    LazyVStack(alignment: .leading, spacing: 0) {
                        ForEach(0..<600) { i in
                            HStack { Text("Row \(i)"); Spacer(); Text("\(i * 37 % 1000)").foregroundStyle(.secondary) }.padding().frame(height: 52)
                            Divider()
                        }
                    }
                } else {
                    LazyVGrid(columns: Array(repeating: GridItem(.flexible()), count: 4)) {
                        ForEach(0..<1200) { i in tile(i).frame(height: 80) }
                    }
                    .padding(.horizontal)
                }
            }
            .overlay(alignment: .bottom) {
                if bench == .glass || bench == .all {
                    Text("Glass").frame(maxWidth: .infinity).frame(height: 180).background(.ultraThinMaterial, in: RoundedRectangle(cornerRadius: 30)).padding()
                }
            }
        }
    }
}

struct BenchRun: View {
    @Environment(\.dismiss) private var dismiss
    @StateObject private var meter = FrameMeter()
    @State private var at = 0
    let benches: [Bench]
    @State private var scroll: UIScrollView?
    @State private var touch = TouchTimer()

    var body: some View {
        let bench = benches[at]
        BenchPage(bench: bench) { view in
            scroll = view
            if bench == .finger { touch.cancelsTouchesInView = false; touch.delegate = touch; view.addGestureRecognizer(touch) }
        }
        .id(bench)
        .overlay(alignment: .top) {
            Text(bench == .finger ? "Drag slowly, then flick, until this closes" : "\(bench.rawValue) (\(at + 1) of \(benches.count)): don't touch")
                .font(.footnote).padding(8).background(.black.opacity(0.7), in: Capsule()).foregroundStyle(.white)
                .allowsHitTesting(false)
        }
        .overlay(alignment: .bottomTrailing) {
            Button("Close") { Log.shared.append("-- \(bench.rawValue): closed by hand"); dismiss() }
                .font(.body.bold()).padding(.horizontal, 20).padding(.vertical, 12)
                .background(.black.opacity(0.7), in: Capsule()).foregroundStyle(.white).padding()
        }
        .task(id: at) { await run(bench) }
        .onDisappear { meter.end(); UIApplication.shared.isIdleTimerDisabled = false }
    }

    private func run(_ bench: Bench) async {
        UIApplication.shared.isIdleTimerDisabled = true
        await pause(1)   // the page's first drawing is not part of the test
        guard !Task.isCancelled else { return }
        let began = CACurrentMediaTime()
        meter.begin()
        meter.onStep = { now in
            guard bench != .finger, bench != .full, let scroll else { return }
            // Down for half the time and back, 1500 points a second, from the clock: a late turn shows as a jump, as in a real scroll.
            let half = bench.seconds / 2, t = (now - began).truncatingRemainder(dividingBy: bench.seconds)
            let place = 1500 * (t < half ? t : bench.seconds - t)
            scroll.contentOffset.y = min(place, max(0, scroll.contentSize.height - scroll.bounds.height))
        }
        await pause(bench.seconds)
        let ended = CACurrentMediaTime(), pace = meter.pace
        meter.end()
        guard !Task.isCancelled else { return }
        Log.shared.add("Pace: \(bench.rawValue)", .info, String(format: "%.1f to %.1f s: ", began, ended) + pace.summary)
        if bench == .finger { Log.shared.add("Touch timing", .info, touch.gaps.gaps.isEmpty ? "no movement seen" : touch.gaps.summary) }
        if at + 1 < benches.count { at += 1 } else { dismiss() }
    }
}

struct SmoothTest: View {
    @State private var running = false
    @State private var single: Bench?
    var body: some View {
        List {
            Section {
                Button("Run all (\(Int(Bench.allCases.reduce(0) { $0 + $1.seconds + 1 })) seconds)") { running = true }
            } footer: { Text("Nine tests scroll by themselves. Only the last one is for your finger.") }
            Section("One at a time") { ForEach(Bench.allCases) { bench in Button(bench.rawValue) { single = bench } } }
            Section { NavigationLink("Scroll by hand and judge") { HandTest() } }
        }
        .navigationTitle("Smoothness")
        .fullScreenCover(isPresented: $running) { BenchRun(benches: Bench.allCases) }
        .fullScreenCover(item: $single) { BenchRun(benches: [$0]) }
    }
}

struct HandTest: View {
    @StateObject private var meter = FrameMeter()
    @State private var shown = false
    var body: some View {
        ScrollView {
            Text(meter.text).padding()
            LazyVGrid(columns: Array(repeating: GridItem(.flexible()), count: 4)) {
                ForEach(0..<200) { i in
                    RoundedRectangle(cornerRadius: 16)
                        .fill(LinearGradient(colors: [Color(hue: Double(i % 40) / 40, saturation: 0.8, brightness: 1), .black], startPoint: .top, endPoint: .bottom))
                        .frame(height: 80)
                        .overlay(TimelineView(.animation(paused: !shown)) { time in
                            Image(systemName: "star.fill").foregroundStyle(.white)
                                .rotationEffect(.degrees(time.date.timeIntervalSinceReferenceDate.truncatingRemainder(dividingBy: 2) * 180))
                        })
                        .shadow(radius: 4)
                }
            }
            .padding()
            Text("End")
        }
        .overlay(alignment: .bottom) {
            VStack {
                Text("Scroll up and down for 10 seconds").font(.footnote)
                HStack {
                    Button("Smooth") { Log.shared.add("Scrolling", .pass, "smooth by eye") }
                    Button("Laggy") { Log.shared.add("Scrolling", .fail, "laggy by eye") }
                }
                HStack {
                    Button("Looks clean") { Log.shared.add("Picture", .pass, "no flicker, dashes or black areas") }
                    Button("Flickers or breaks") { Log.shared.add("Picture", .fail, "flicker, dashes or black areas") }
                }
            }
            .buttonStyle(.bordered)
            .padding().background(.ultraThinMaterial, in: RoundedRectangle(cornerRadius: 20)).padding()
        }
        .navigationTitle("Smoothness")
        .onAppear {
            meter.begin()
            shown = true
        }
        .onDisappear { meter.end(); shown = false }
    }
}

// MARK: - Flashlight

struct TorchTest: View {
    @State private var note = ""
    var body: some View {
        List {
            Section {
                Text(note)
            } footer: { Text("Apps reach the flashlight through the camera, which this port does not have yet. Use the Control Center button.") }
            Verdict(name: "Flashlight", question: "Did the Control Center button light it?")
        }
        .navigationTitle("Flashlight")
        .onAppear {
            let device = AVCaptureDevice.default(for: .video)
            note = device?.hasTorch == true ? "Apps can use the flashlight" : "Apps can't see the flashlight"
        }
    }
}

// MARK: - Files, photos, keyboard

struct PickerTest: View {
    @State private var files = false
    @State private var photo: PhotosPickerItem?
    @State private var text = ""
    var body: some View {
        List {
            Section {
                Button("Open the file browser") {
                    Log.shared.append("-- file browser: opening")
                    files = true
                }
                PhotosPicker("Open the photo picker", selection: $photo)
                TextField("Type here", text: $text)
            } footer: { Text("Also open the Files app itself from the Home Screen.") }
            Verdict(name: "File browser", question: "Did the file browser show folders?")
            Verdict(name: "Files app", question: "Did the Files app open without closing?")
            Verdict(name: "Keyboard", question: "Did the keyboard type normally?")
        }
        .navigationTitle("Files and typing")
        .fileImporter(isPresented: $files, allowedContentTypes: [.item]) { result in
            switch result {
            case .success(let url): Log.shared.add("File picked", .pass, url.lastPathComponent)
            case .failure(let error): Log.shared.add("File picked", .fail, error.localizedDescription)
            }
        }
    }
}
