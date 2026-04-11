import SwiftUI

// MARK: - ContentView

struct ContentView: View {
    let document: PDFXDocument

    @State private var currentPage: Int = 0
    @State private var zoomLevel: Double = 1.0
    @State private var selectedOverlayId: String = "none"

    // Derived list of overlay profiles for the toolbar picker.
    private var profiles: [(id: String, name: String)] {
        var items: [(id: String, name: String)] = [("none", "No Overlay")]
        for profile in document.overlayProfiles {
            if let id   = profile["id"]   as? String,
               let name = profile["name"] as? String {
                items.append((id, name))
            }
        }
        return items
    }

    var body: some View {
        HSplitView {
            // Left sidebar - page thumbnails
            ThumbnailSidebar(
                document: document,
                currentPage: $currentPage
            )
            .frame(minWidth: 160, idealWidth: 180, maxWidth: 220)

            // Right pane - main page view
            PageView(
                document: document,
                currentPage: currentPage,
                zoomLevel: zoomLevel,
                selectedOverlayId: selectedOverlayId
            )
            .frame(minWidth: 400, maxWidth: .infinity)
        }
        .toolbar {
            toolbarContent
        }
        .navigationTitle(
            document.pageCount > 0
                ? "Page \(currentPage + 1) of \(document.pageCount)"
                : "PDFXReader"
        )
    }

    // MARK: Toolbar

    @ToolbarContentBuilder
    private var toolbarContent: some ToolbarContent {
        // Zoom out
        ToolbarItem(id: "zoom-out", placement: .primaryAction) {
            Button {
                zoomLevel = max(0.25, zoomLevel - 0.25)
            } label: {
                Label("Zoom Out", systemImage: "minus.magnifyingglass")
            }
            .help("Zoom out")
            .disabled(zoomLevel <= 0.25)
        }

        // Zoom level indicator
        ToolbarItem(id: "zoom-label", placement: .primaryAction) {
            Text(String(format: "%.0f%%", zoomLevel * 100))
                .monospacedDigit()
                .frame(minWidth: 48)
        }

        // Zoom in
        ToolbarItem(id: "zoom-in", placement: .primaryAction) {
            Button {
                zoomLevel = min(4.0, zoomLevel + 0.25)
            } label: {
                Label("Zoom In", systemImage: "plus.magnifyingglass")
            }
            .help("Zoom in")
            .disabled(zoomLevel >= 4.0)
        }

        // Reset zoom
        ToolbarItem(id: "zoom-reset", placement: .primaryAction) {
            Button {
                zoomLevel = 1.0
            } label: {
                Label("Reset Zoom", systemImage: "1.magnifyingglass")
            }
            .help("Reset zoom to 100%")
        }

        // Overlay picker
        ToolbarItem(id: "overlay-picker", placement: .primaryAction) {
            Picker("Colour Overlay", selection: $selectedOverlayId) {
                ForEach(profiles, id: \.id) { profile in
                    Text(profile.name).tag(profile.id)
                }
            }
            .pickerStyle(.menu)
            .frame(minWidth: 140)
            .help("Select a colour overlay for accessibility")
        }

        // Fixed/Reflow toggle - disabled in Phase 1
        ToolbarItem(id: "reflow-toggle", placement: .primaryAction) {
            Button {
                // Reflow is not implemented in Phase 1.
            } label: {
                Label("Reflow", systemImage: "text.alignleft")
            }
            .disabled(true)
            .help("Available in a future version")
        }
    }
}

// MARK: - Preview

#if DEBUG
#Preview {
    // Provide a minimal stand-in document for canvas previews.
    // The real document requires a live .pdfx file.
    Text("Open a .pdfx file to get started.")
        .frame(width: 640, height: 480)
}
#endif
