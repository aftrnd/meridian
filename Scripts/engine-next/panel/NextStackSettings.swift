// Next Stack Settings: a small window that floats over the test Steam
// (run-steam.sh) and chooses what a game gets from the engine as it starts.
//
// Each change runs "run-steam.sh games", which writes the settings for every
// program of every game in that Steam's library (Wine patch 0007), so the next
// game started takes them; one already running keeps what it started with.
// What was chosen is kept in <build root>/work/steam/settings.json, and every
// change is logged with its time in settings.log beside it. Closing the window
// hides it; its icon in the menu bar shows it again, or quits.
//
//   run-steam.sh panel     builds this file into an app and opens it

import AppKit
import SwiftUI

// MARK: - Settings

struct EngineSettings: Codable, Equatable {
    var performanceOverlay = false
    var metalFXUpscaling = false
    var directTenBit = true
    var hdr = true
    var framesQueued = 2
    var frameRateLimit = 0
    var mouseReportsAtOnce = true
    var recordFrames = false

    init() {}

    /// A setting missing from an older file keeps its default.
    init(from decoder: Decoder) throws {
        let values = try decoder.container(keyedBy: CodingKeys.self)
        let defaults = EngineSettings()
        performanceOverlay = try values.decodeIfPresent(Bool.self, forKey: .performanceOverlay) ?? defaults.performanceOverlay
        metalFXUpscaling = try values.decodeIfPresent(Bool.self, forKey: .metalFXUpscaling) ?? defaults.metalFXUpscaling
        directTenBit = try values.decodeIfPresent(Bool.self, forKey: .directTenBit) ?? defaults.directTenBit
        hdr = try values.decodeIfPresent(Bool.self, forKey: .hdr) ?? defaults.hdr
        framesQueued = try values.decodeIfPresent(Int.self, forKey: .framesQueued) ?? defaults.framesQueued
        frameRateLimit = try values.decodeIfPresent(Int.self, forKey: .frameRateLimit) ?? defaults.frameRateLimit
        mouseReportsAtOnce = try values.decodeIfPresent(Bool.self, forKey: .mouseReportsAtOnce) ?? defaults.mouseReportsAtOnce
        recordFrames = try values.decodeIfPresent(Bool.self, forKey: .recordFrames) ?? defaults.recordFrames
    }

    /// What "run-steam.sh games" is given: only what differs from the engine's own.
    /// MERIDIAN_UNIX_ reaches what macOS reads itself; DXMT_CONFIG is DXMT's
    /// options, separated by semicolons; DXMT_FRAME_LOG is the folder it records in.
    func assignments(recordings: URL) -> [String] {
        var names: [String] = []
        var dxmt: [String] = []
        if performanceOverlay { names.append("MERIDIAN_UNIX_MTL_HUD_ENABLED=1") }
        if metalFXUpscaling { names.append("DXMT_METALFX_SPATIAL_SWAPCHAIN=1") }
        if !mouseReportsAtOnce { names.append("MERIDIAN_UNIX_WINE_MAC_HOLD_MOUSE_REPORTS=1") }
        if !directTenBit { dxmt.append("dxgi.directTenBitLayer=False") }
        if !hdr { dxmt.append("dxgi.forceSDR=True") }
        if framesQueued != 2 { dxmt.append("dxgi.maxQueuedFrames=\(framesQueued)") }
        if frameRateLimit > 0 { dxmt.append("d3d11.preferredMaxFrameRate=\(frameRateLimit)") }
        if !dxmt.isEmpty { names.append("DXMT_CONFIG=" + dxmt.joined(separator: ";")) }
        // MTL_CAPTURE_ENABLED lets capture.py take a frame of the game as it runs.
        if recordFrames { names += ["DXMT_FRAME_LOG=" + recordings.path, "MERIDIAN_UNIX_MTL_CAPTURE_ENABLED=1"] }
        return names
    }
}

// MARK: - Model

@MainActor
final class Model: ObservableObject {
    @Published var settings: EngineSettings {
        didSet { if settings != oldValue { save(); apply() } }
    }
    @Published private(set) var status = "Saving…"
    @Published private(set) var failed = false
    /// Called once no save is running: quitting waits for it.
    var whenSaved: (() -> Void)?
    var isSaving: Bool { saving }

    private let script: URL
    private let buildRoot: URL
    private let store: URL
    private let recordings: URL
    private var saving = false
    private var again = false

    init(scripts: URL, buildRoot: URL) {
        script = scripts.appendingPathComponent("run-steam.sh")
        self.buildRoot = buildRoot
        store = buildRoot.appendingPathComponent("work/steam/settings.json")
        recordings = buildRoot.appendingPathComponent("work/steam/frames")
        // DXMT writes into this folder and doesn't make it.
        try? FileManager.default.createDirectory(at: recordings, withIntermediateDirectories: true)
        settings = (try? JSONDecoder().decode(EngineSettings.self, from: Data(contentsOf: store))) ?? EngineSettings()
        // What the games have may differ from what was kept (a game set by hand,
        // a game added since), so the kept settings are written once at the start.
        apply()
    }

    private func save() {
        let encoder = JSONEncoder()
        encoder.outputFormatting = [.prettyPrinted, .sortedKeys]
        try? FileManager.default.createDirectory(at: store.deletingLastPathComponent(), withIntermediateDirectories: true)
        try? encoder.encode(settings).write(to: store, options: .atomic)
    }

    /// One run at a time; a change made while one runs is written right after it.
    private func apply() {
        if saving { again = true; return }
        saving = true
        failed = false
        status = "Saving…"
        let arguments = [script.path, "games"] + settings.assignments(recordings: recordings)
        var environment = ProcessInfo.processInfo.environment
        environment["BUILD_ROOT"] = buildRoot.path
        Task.detached {
            let (code, output) = Self.run(arguments, environment)
            await MainActor.run { self.finish(code: code, output: output) }
        }
    }

    private func finish(code: Int32, output: String) {
        let plain = output.replacingOccurrences(of: "\u{1B}\\[[0-9;]*m", with: "", options: .regularExpression)
        let last = plain.split(whereSeparator: \.isNewline).last.map(String.init) ?? ""
        failed = code != 0
        if failed {
            status = "Not saved. \(last)"
        } else {
            // "Saved for 3 games, 41 programs: ..." shown up to the colon.
            status = String(last.prefix { $0 != ":" }) + "."
        }
        saving = false
        if again {
            again = false
            apply()
        } else if let whenSaved {
            self.whenSaved = nil
            whenSaved()
        }
    }

    nonisolated private static func run(_ arguments: [String], _ environment: [String: String]) -> (Int32, String) {
        let process = Process()
        process.executableURL = URL(fileURLWithPath: "/bin/bash")
        process.arguments = arguments
        process.environment = environment
        let pipe = Pipe()
        process.standardOutput = pipe
        process.standardError = pipe
        do {
            try process.run()
        } catch {
            return (-1, error.localizedDescription)
        }
        let data = pipe.fileHandleForReading.readDataToEndOfFile()
        process.waitUntilExit()
        return (process.terminationStatus, String(decoding: data, as: UTF8.self))
    }
}

// MARK: - Window

struct SettingsView: View {
    @ObservedObject var model: Model

    var body: some View {
        Form {
            Section("On Screen") {
                Toggle(isOn: $model.settings.performanceOverlay) {
                    Text("Performance overlay")
                    Text("Apple's Metal HUD: frame rate, frame times, Game Mode, and Direct or Composited.")
                }
            }
            Section("Measure") {
                Toggle(isOn: $model.settings.recordFrames) {
                    Text("Record where each frame's time goes")
                    Text("Every pass on the GPU and every wait, written to a file to read afterwards. The frame rate stays the same.")
                }
            }
            Section("Picture") {
                Toggle(isOn: $model.settings.metalFXUpscaling) {
                    Text("MetalFX upscaling")
                    Text("Apple's upscaler takes the game's picture up to the screen's own size, at most twice as wide and tall. It acts only on a picture smaller than the screen, such as 1440p in exclusive full screen on a 5K screen. A game that scales inside itself hands over the full size, and this has nothing to do: Far Far West always does.")
                }
                Toggle(isOn: $model.settings.directTenBit) {
                    Text("10-bit pictures straight to the screen")
                    Text("For games that draw 10-bit pictures, such as Far Far West. Off is the old way, to compare.")
                }
                Toggle(isOn: $model.settings.hdr) {
                    Text("HDR")
                    Text("Games are told this screen can show HDR, as it reports extra brightness. Off: SDR only.")
                }
            }
            Section("Mouse") {
                Toggle(isOn: $model.settings.mouseReportsAtOnce) {
                    Text("Every mouse move at once")
                    Text("Each move reaches the game as the mouse reports it. Off is Wine 12's own way, which held some back until the next move, to compare.")
                }
            }
            Section("Frames") {
                Picker(selection: $model.settings.framesQueued) {
                    Text("1").tag(1)
                    Text("2").tag(2)
                    Text("3").tag(3)
                } label: {
                    Text("Frames queued ahead")
                    Text("Fewer means less input delay. Windows uses 3.")
                }
                .pickerStyle(.segmented)
                Picker("Frame rate limit", selection: $model.settings.frameRateLimit) {
                    Text("None").tag(0)
                    Text("30").tag(30)
                    Text("60").tag(60)
                    Text("120").tag(120)
                }
            }
            Section("Not Built Yet") {
                Toggle(isOn: .constant(false)) {
                    Text("Frame generation")
                    Text("Not in this engine yet.")
                }
                .disabled(true)
            }
            Section {
                HStack(alignment: .firstTextBaseline) {
                    Text(model.status)
                        .foregroundStyle(model.failed ? Color.red : Color.secondary)
                    Spacer()
                    Button("Defaults") { model.settings = EngineSettings() }
                        .disabled(model.settings == EngineSettings())
                }
            } footer: {
                Text("Picture, Measure and Frames are for DirectX 10 and 11 games. A game takes these as it starts; one already running keeps what it started with.")
            }
        }
        .formStyle(.grouped)
        // The window is as tall as what it holds, so nothing scrolls out of view.
        .scrollDisabled(true)
        .frame(width: 400)
        .fixedSize(horizontal: false, vertical: true)
    }
}

@MainActor
final class AppDelegate: NSObject, NSApplicationDelegate {
    private var panel: NSPanel?
    private var statusItem: NSStatusItem?
    private var model: Model?

    func applicationDidFinishLaunching(_ notification: Notification) {
        let arguments = CommandLine.arguments
        guard arguments.count >= 3 else {
            let alert = NSAlert()
            alert.messageText = "Open this window with run-steam.sh panel."
            alert.runModal()
            NSApp.terminate(nil)
            return
        }
        let model = Model(scripts: URL(fileURLWithPath: arguments[1]).standardizedFileURL,
                          buildRoot: URL(fileURLWithPath: arguments[2]).standardizedFileURL)
        self.model = model
        // A click makes it the active window, so its switches show their colour;
        // a panel that never activates draws them grey, on or off.
        let panel = NSPanel(contentRect: NSRect(x: 0, y: 0, width: 400, height: 640),
                            styleMask: [.titled, .closable, .utilityWindow],
                            backing: .buffered, defer: false)
        panel.title = "Next Stack"
        // Above other apps' windows, and in every Space, a full screen game's too.
        panel.level = .floating
        panel.collectionBehavior = [.canJoinAllSpaces, .fullScreenAuxiliary]
        panel.hidesOnDeactivate = false
        panel.isReleasedWhenClosed = false
        panel.contentView = NSHostingView(rootView: SettingsView(model: model))
        if let screen = NSScreen.main?.visibleFrame {
            panel.setFrameTopLeftPoint(NSPoint(x: screen.maxX - panel.frame.width - 20, y: screen.maxY - 20))
        }
        // Where it was moved to last time, when there is such a place.
        panel.setFrameAutosaveName("Next Stack")
        panel.orderFrontRegardless()
        self.panel = panel

        // Closing the window hides it; the menu bar brings it back.
        let item = NSStatusBar.system.statusItem(withLength: NSStatusItem.squareLength)
        item.button?.image = NSImage(systemSymbolName: "slider.horizontal.3", accessibilityDescription: "Next Stack")
        let menu = NSMenu()
        let show = NSMenuItem(title: "Show Next Stack", action: #selector(showPanel), keyEquivalent: "")
        show.target = self
        menu.addItem(show)
        menu.addItem(.separator())
        let quit = NSMenuItem(title: "Quit", action: #selector(NSApplication.terminate(_:)), keyEquivalent: "q")
        quit.target = NSApp
        menu.addItem(quit)
        item.menu = menu
        statusItem = item
    }

    @objc private func showPanel() {
        panel?.orderFrontRegardless()
    }

    func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool {
        false
    }

    /// Opened again (run-steam.sh panel, while this one runs): show the window.
    func applicationShouldHandleReopen(_ sender: NSApplication, hasVisibleWindows flag: Bool) -> Bool {
        showPanel()
        return false
    }

    /// A save cut short would leave the games with half of a change.
    func applicationShouldTerminate(_ sender: NSApplication) -> NSApplication.TerminateReply {
        guard let model, model.isSaving else { return .terminateNow }
        model.whenSaved = { NSApp.reply(toApplicationShouldTerminate: true) }
        return .terminateLater
    }
}

@main
struct NextStackSettings {
    @MainActor
    static func main() {
        let app = NSApplication.shared
        let delegate = AppDelegate()
        app.delegate = delegate
        app.setActivationPolicy(.accessory)
        app.run()
    }
}
