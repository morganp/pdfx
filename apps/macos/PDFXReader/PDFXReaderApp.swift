import SwiftUI
import UniformTypeIdentifiers

@main
struct PDFXReaderApp: App {
    var body: some Scene {
        DocumentGroup(viewing: PDFXDocument.self) { file in
            ContentView(document: file.document)
        }
        .commands {
            // Replace the default "New" command since PDFXReader is view-only.
            CommandGroup(replacing: .newItem) {}
        }
    }
}
