import SwiftUI

// MARK: - Thumbnail cache entry

private struct ThumbnailEntry: Identifiable {
    let id: Int        // page index
    var image: NSImage?
}

// MARK: - ThumbnailSidebar

struct ThumbnailSidebar: View {
    let document: PDFXDocument
    @Binding var currentPage: Int

    // Thumbnail images keyed by page index.
    @State private var thumbnails: [Int: NSImage] = [:]
    // Set of page indices currently being rendered.
    @State private var rendering: Set<Int> = []

    private let thumbPixelSize = 128
    private let thumbDisplayWidth: CGFloat = 64

    var body: some View {
        // List(selection:) with non-optional Int requires macOS 13.
        // Use plain List with tap-gesture selection for macOS 12 compatibility.
        List {
            ForEach(0 ..< document.pageCount, id: \.self) { pageIndex in
                pageRow(for: pageIndex)
                    .contentShape(Rectangle())
                    .onTapGesture { currentPage = pageIndex }
                    .onAppear { requestThumbnail(for: pageIndex) }
            }
        }
        .listStyle(.sidebar)
        .frame(minWidth: 160)
    }

    // MARK: Row builder

    @ViewBuilder
    private func pageRow(for pageIndex: Int) -> some View {
        VStack(spacing: 4) {
            Group {
                if let img = thumbnails[pageIndex] {
                    Image(nsImage: img)
                        .resizable()
                        .aspectRatio(contentMode: .fit)
                        .frame(width: thumbDisplayWidth)
                        .cornerRadius(3)
                        .shadow(radius: 1)
                } else {
                    // Placeholder while rendering.
                    RoundedRectangle(cornerRadius: 3)
                        .fill(Color(nsColor: .windowBackgroundColor))
                        .frame(width: thumbDisplayWidth,
                               height: thumbDisplayWidth * 1.414) // A4 ratio approx
                        .overlay(
                            ProgressView()
                                .scaleEffect(0.6)
                        )
                }
            }
            Text("Page \(pageIndex + 1)")
                .font(.caption2)
                .foregroundStyle(.secondary)
        }
        .padding(.vertical, 4)
        // Highlight the selected row with a subtle accent background.
        .background(
            pageIndex == currentPage
                ? Color.accentColor.opacity(0.15)
                : Color.clear,
            in: RoundedRectangle(cornerRadius: 4)
        )
    }

    // MARK: Async thumbnail rendering

    /// Kicks off an async Task to render the thumbnail for pageIndex if not
    /// already cached or in-flight.
    private func requestThumbnail(for pageIndex: Int) {
        guard thumbnails[pageIndex] == nil,
              !rendering.contains(pageIndex) else { return }
        rendering.insert(pageIndex)

        // Capture the path and page index so the Task is fully self-contained.
        guard let vectorPath = document.bridge?.vectorContentPath(at: pageIndex) else {
            rendering.remove(pageIndex)
            return
        }
        let pdfPageIdx = document.bridge?.pageIndex(at: pageIndex) ?? 0
        let size = thumbPixelSize

        Task.detached(priority: .utility) {
            let image = await renderThumbnail(
                vectorPath: vectorPath,
                pdfPageIndex: pdfPageIdx,
                pixelSize: size
            )
            await MainActor.run {
                thumbnails[pageIndex] = image
                rendering.remove(pageIndex)
            }
        }
    }
}

// MARK: - Off-main rendering helper

/// Renders a thumbnail image for the PDF at vectorPath at the given square
/// pixel size.  Returns a white placeholder NSImage if the renderer fails.
private func renderThumbnail(vectorPath: String, pdfPageIndex: Int, pixelSize: Int) async -> NSImage {
    // PDFXPageRendererBridge is not thread-safe; keep it on this Task's thread.
    guard let renderer = try? PDFXPageRendererBridge(pdfStreamPath: vectorPath, pageIndex: pdfPageIndex) else {
        NSLog("[ThumbnailSidebar] renderer init failed for %@", vectorPath)
        return placeholderImage(size: pixelSize)
    }

    guard let rgbaData = renderer.renderToRGBA(withWidth: pixelSize,
                                               height: pixelSize) else {
        NSLog("[ThumbnailSidebar] renderToRGBA failed for %@", vectorPath)
        return placeholderImage(size: pixelSize)
    }

    // Convert raw RGBA bytes to an NSImage.
    let bitmapRep = NSBitmapImageRep(
        bitmapDataPlanes: nil,
        pixelsWide: pixelSize,
        pixelsHigh: pixelSize,
        bitsPerSample: 8,
        samplesPerPixel: 4,
        hasAlpha: true,
        isPlanar: false,
        colorSpaceName: .deviceRGB,
        bytesPerRow: pixelSize * 4,
        bitsPerPixel: 32
    )

    guard let rep = bitmapRep,
          let bitmapData = rep.bitmapData else {
        return placeholderImage(size: pixelSize)
    }

    rgbaData.copyBytes(to: bitmapData, count: rgbaData.count)

    let nsImage = NSImage(size: NSSize(width: pixelSize, height: pixelSize))
    nsImage.addRepresentation(rep)
    return nsImage
}

private func placeholderImage(size: Int) -> NSImage {
    let img = NSImage(size: NSSize(width: size, height: size))
    img.lockFocus()
    NSColor.white.setFill()
    NSBezierPath.fill(NSRect(x: 0, y: 0, width: size, height: size))
    img.unlockFocus()
    return img
}

// MARK: - Preview

#if DEBUG
#Preview {
    ThumbnailSidebar(
        document: PDFXDocument.preview,
        currentPage: .constant(0)
    )
    .frame(width: 180, height: 400)
}
#endif
