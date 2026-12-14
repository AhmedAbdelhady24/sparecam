import Foundation
import SystemExtensions

final class ExtensionActivator: NSObject, OSSystemExtensionRequestDelegate, ObservableObject {
    @Published var message = "The system camera appears in Teams, FaceTime, and Photo Booth after macOS approves the extension. That approval needs an Apple Developer Program signature and the app in /Applications."

    func activate() {
        let request = OSSystemExtensionRequest.activationRequest(
            forExtensionWithIdentifier: "com.sparecam.app.camera",
            queue: .main
        )
        request.delegate = self
        OSSystemExtensionManager.shared.submitRequest(request)
        message = "Asking macOS to enable the SpareCam camera…"
    }

    func request(_ request: OSSystemExtensionRequest, actionForReplacingExtension existing: OSSystemExtensionProperties, withExtension ext: OSSystemExtensionProperties) -> OSSystemExtensionRequest.ReplacementAction {
        .replace
    }

    func requestNeedsUserApproval(_ request: OSSystemExtensionRequest) {
        message = "Approve SpareCam in System Settings, then pick it in Teams."
    }

    func request(_ request: OSSystemExtensionRequest, didFinishWithResult result: OSSystemExtensionRequest.Result) {
        FrameWriter.shared.feedsExtension = true
        message = "SpareCam is available as a camera. Select it in Teams, FaceTime, or Photo Booth."
    }

    func request(_ request: OSSystemExtensionRequest, didFailWithError error: Error) {
        message = "The camera extension did not activate. \(error.localizedDescription) Sign the app with your Apple Developer Team ID, copy it to /Applications, and try again."
    }
}
