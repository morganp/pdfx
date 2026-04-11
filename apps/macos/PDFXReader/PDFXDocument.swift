import SwiftUI
import UniformTypeIdentifiers

// MARK: - Custom UTType

extension UTType {
    /// The custom Uniform Type Identifier for .pdfx documents.
    /// Declared as an imported type in Info.plist so the system associates
    /// the extension with this app.
    static let pdfxDocument = UTType(
        importedAs: "com.pdfxreader.pdfx",
        conformingTo: .zip
    )
}

// MARK: - PDFXDocument

/// A read-only SwiftUI FileDocument that backs a single .pdfx file.
/// On init it writes the file bytes to a temporary path so that the C++
/// bridge (which needs a filesystem path) can open the archive.
final class PDFXDocument: FileDocument {

    // MARK: FileDocument conformance

    static var readableContentTypes: [UTType] { [.pdfxDocument] }

    // PDFXReader is view-only - writing is not supported in Phase 1.
    static var writableContentTypes: [UTType] { [] }

    // MARK: Core bridge

    /// The Objective-C++ bridge to pdfx::PDFXContainer.
    /// Nil if the document failed to open (an error is logged in that case).
    private(set) var bridge: PDFXDocumentBridge?

    /// The temp-file URL we wrote the document bytes to.
    /// Kept alive for the lifetime of this object so the C++ bridge can
    /// continue reading the extracted archive.
    private var tempURL: URL?

    // MARK: Init

    init(configuration: ReadConfiguration) throws {
        guard let data = configuration.file.regularFileContents else {
            throw CocoaError(.fileReadCorruptFile)
        }

        // Write to a temp file so PDFXContainer can open it by path.
        let tmpDir  = FileManager.default.temporaryDirectory
        let tmpFile = tmpDir.appendingPathComponent(
            UUID().uuidString + ".pdfx"
        )
        try data.write(to: tmpFile, options: .atomic)
        self.tempURL = tmpFile

        // Swift imports initWithPath:error: as a throwing init (or optional init).
        // try? handles both cases: returns nil on throw or on nil return.
        self.bridge = try? PDFXDocumentBridge(path: tmpFile.path)
        if self.bridge == nil {
            NSLog("[PDFXDocument] Failed to open archive at %@", tmpFile.path)
        }
    }

    // FileDocument requires a write implementation even for view-only docs.
    func fileWrapper(configuration: WriteConfiguration) throws -> FileWrapper {
        // Phase 1: read-only. Return whatever bytes we received (no editing).
        guard let url = tempURL,
              let data = try? Data(contentsOf: url) else {
            throw CocoaError(.fileWriteUnknown)
        }
        return FileWrapper(regularFileWithContents: data)
    }

    // MARK: Convenience accessors

    var pageCount: Int {
        Int(bridge?.pageCount ?? 0)
    }

    func pageSize(at index: Int) -> CGSize {
        bridge?.pageSize(at: index) ?? .zero
    }

    /// Array of overlay-profile dictionaries; see PDFXBridge.h for key names.
    var overlayProfiles: [[String: Any]] {
        (bridge?.overlayProfiles() as? [[String: Any]]) ?? []
    }

    // MARK: Preview support

    /// Convenience init for SwiftUI previews only.
    /// ReadConfiguration has no public initializer so previews use this path instead.
    #if DEBUG
    static var preview: PDFXDocument { PDFXDocument(previewBridge: nil) }

    private init(previewBridge: PDFXDocumentBridge?) {
        self.bridge = previewBridge
        self.tempURL = nil
    }
    #endif

    // MARK: Lifecycle

    deinit {
        // Clean up the temp file we created in init.
        if let url = tempURL {
            try? FileManager.default.removeItem(at: url)
        }
    }
}
