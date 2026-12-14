import SwiftUI

@main
struct SpareCamApp: App {
    var body: some Scene {
        WindowGroup {
            ContentView()
        }
        .defaultSize(width: 1080, height: 760)
        .windowStyle(.automatic)
        .windowResizability(.contentMinSize)
    }
}
