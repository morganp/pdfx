import SwiftUI
import UniformTypeIdentifiers
import AppKit

@main
struct PDFXReaderApp: App {
    var body: some Scene {
        DocumentGroup(viewing: PDFXDocument.self) { file in
            ContentView(document: file.document)
        }
        .commands {
            // Remove the default New command - PDFXReader is view-only.
            CommandGroup(replacing: .newItem) {}

            // Add "Open PDF..." alongside the standard "Open..." command.
            CommandGroup(after: .newItem) {
                Button("Open PDF\u{2026}") {
                    PDFOpener.openPDF()
                }
                .keyboardShortcut("o", modifiers: [.command, .shift])
            }
        }
    }
}

// MARK: - PDFOpener

/// Presents a native NSOpenPanel filtered to PDF files and opens the selected
/// file through NSDocumentController so it enters the normal SwiftUI document
/// lifecycle (new window, document state, etc.).
enum PDFOpener {
    static func openPDF() {
        let panel = NSOpenPanel()
        panel.title = "Open PDF"
        panel.message = "Choose a PDF file to open"
        // allowedContentTypes with UTType.pdf is broken on macOS 26;
        // allowedFileTypes (extension-based) works reliably on all versions.
        panel.allowedFileTypes = ["pdf"]
        panel.allowsMultipleSelection = false
        panel.canChooseFiles = true
        panel.canChooseDirectories = false

        guard panel.runModal() == .OK, let url = panel.url else { return }

        NSDocumentController.shared.openDocument(
            withContentsOf: url,
            display: true
        ) { _, _, error in
            if let error {
                NSLog("[PDFXReader] Failed to open PDF at %@: %@",
                      url.path, error.localizedDescription)
            }
        }
    }
}
