import SwiftUI
import MetalKit
import simd

// MARK: - Uniform structs (must match Shaders.metal layout)

/// Passed to the overlay fragment shaders via [[buffer(0)]].
struct OverlayUniforms {
    var overlayColor: SIMD4<Float>  // (r, g, b, opacity) all in [0, 1]
}

// MARK: - PageView (NSViewRepresentable)

struct PageView: NSViewRepresentable {
    let document: PDFXDocument
    var currentPage: Int
    var zoomLevel: Double
    var selectedOverlayId: String

    func makeNSView(context: Context) -> PDFXMetalView {
        let view = PDFXMetalView(document: document)
        view.currentPage      = currentPage
        view.zoomLevel        = zoomLevel
        view.selectedOverlayId = selectedOverlayId
        return view
    }

    func updateNSView(_ nsView: PDFXMetalView, context: Context) {
        nsView.currentPage      = currentPage
        nsView.zoomLevel        = zoomLevel
        nsView.selectedOverlayId = selectedOverlayId
        nsView.setNeedsDisplay(nsView.bounds)
    }
}

// MARK: - PDFXMetalView

/// An MTKView subclass that acts as its own MTKViewDelegate.
/// Rendering pipeline:
///   Pass 1 - blit the rasterised page as a full-screen textured quad.
///   Pass 2 - apply colour overlay (multiply or screen blend) on top.
@MainActor
final class PDFXMetalView: MTKView {

    // MARK: Public state (set by PageView.updateNSView)

    var currentPage: Int = 0 {
        didSet { invalidateRenderer(); setNeedsDisplay(bounds) }
    }
    var zoomLevel: Double = 1.0 {
        didSet { setNeedsDisplay(bounds) }
    }
    var selectedOverlayId: String = "none" {
        didSet { setNeedsDisplay(bounds) }
    }

    // MARK: Private Metal state

    private let document: PDFXDocument
    private var commandQueue: MTLCommandQueue?
    private var pagePipeline: MTLRenderPipelineState?
    private var overlayMultiplyPipeline: MTLRenderPipelineState?
    private var overlayScreenPipeline: MTLRenderPipelineState?
    private var vertexBuffer: MTLBuffer?

    // Cached renderer for the current page.
    private var pageRenderer: PDFXPageRendererBridge?
    // Cached Metal texture for the current page at the last rendered size.
    private var pageTexture: MTLTexture?
    private var lastDrawableSize: CGSize = .zero

    // MARK: Init

    init(document: PDFXDocument) {
        self.document = document
        guard let device = MTLCreateSystemDefaultDevice() else {
            // Fall back to a non-Metal view - rendering will be a black rect.
            super.init(frame: .zero, device: nil)
            return
        }
        super.init(frame: .zero, device: device)
        self.commandQueue   = device.makeCommandQueue()
        self.delegate       = self
        self.enableSetNeedsDisplay = true
        self.isPaused       = true
        self.clearColor     = MTLClearColorMake(0.15, 0.15, 0.15, 1.0)
        self.colorPixelFormat = .bgra8Unorm

        buildPipelines(device: device)
        buildVertexBuffer(device: device)
        refreshRenderer()
    }

    @available(*, unavailable)
    required init(coder: NSCoder) { fatalError("init(coder:) not implemented") }

    // MARK: Pipeline construction

    private func buildPipelines(device: MTLDevice) {
        guard let library = device.makeDefaultLibrary() else {
            NSLog("[PDFXMetalView] makeDefaultLibrary() returned nil - shaders not compiled")
            return
        }

        let pageVtx  = library.makeFunction(name: "pageVertex")
        let pageFrag = library.makeFunction(name: "pageFragment")
        let mulFrag  = library.makeFunction(name: "overlayMultiplyFragment")
        let scrFrag  = library.makeFunction(name: "overlayScreenFragment")

        let desc = MTLRenderPipelineDescriptor()
        desc.colorAttachments[0].pixelFormat = colorPixelFormat

        // Page pipeline (no blending - opaque blit)
        desc.vertexFunction   = pageVtx
        desc.fragmentFunction = pageFrag
        pagePipeline = try? device.makeRenderPipelineState(descriptor: desc)

        // Overlay multiply pipeline (src-over blending)
        configureBlending(on: desc.colorAttachments[0])
        desc.fragmentFunction = mulFrag
        overlayMultiplyPipeline = try? device.makeRenderPipelineState(descriptor: desc)

        // Overlay screen pipeline
        desc.fragmentFunction = scrFrag
        overlayScreenPipeline = try? device.makeRenderPipelineState(descriptor: desc)
    }

    private func configureBlending(on attachment: MTLRenderPipelineColorAttachmentDescriptor) {
        attachment.isBlendingEnabled             = true
        attachment.rgbBlendOperation             = .add
        attachment.alphaBlendOperation           = .add
        attachment.sourceRGBBlendFactor          = .one
        attachment.sourceAlphaBlendFactor        = .one
        attachment.destinationRGBBlendFactor     = .oneMinusSourceAlpha
        attachment.destinationAlphaBlendFactor   = .oneMinusSourceAlpha
    }

    /// Full-screen quad: 4 vertices with position (NDC) and UV.
    ///   layout: x, y, u, v  (Float32 each)
    private func buildVertexBuffer(device: MTLDevice) {
        let verts: [Float] = [
            //  x      y     u    v
            -1.0,  -1.0,  0.0, 1.0,   // bottom-left
             1.0,  -1.0,  1.0, 1.0,   // bottom-right
            -1.0,   1.0,  0.0, 0.0,   // top-left
             1.0,   1.0,  1.0, 0.0,   // top-right
        ]
        vertexBuffer = device.makeBuffer(
            bytes: verts,
            length: verts.count * MemoryLayout<Float>.stride,
            options: .storageModeShared
        )
    }

    // MARK: Renderer management

    private func refreshRenderer() {
        guard document.pageCount > 0 else { pageRenderer = nil; return }
        let idx = min(currentPage, document.pageCount - 1)
        guard let path = document.bridge?.vectorContentPath(at: idx) else {
            pageRenderer = nil; return
        }
        let pageIdx = document.bridge?.pageIndex(at: idx) ?? 0
        pageRenderer = try? PDFXPageRendererBridge(pdfStreamPath: path, pageIndex: pageIdx)
        if pageRenderer == nil {
            NSLog("[PDFXMetalView] renderer init failed for page %d", idx)
        }
        pageTexture = nil // force texture rebuild
    }

    private func invalidateRenderer() {
        pageRenderer = nil
        pageTexture  = nil
        refreshRenderer()
    }

    // MARK: Texture upload

    private func uploadTexture(rgba: NSData, width: Int, height: Int) -> MTLTexture? {
        guard let device else { return nil }
        let desc = MTLTextureDescriptor.texture2DDescriptor(
            pixelFormat: .rgba8Unorm,
            width:  width,
            height: height,
            mipmapped: false
        )
        desc.usage = .shaderRead
        guard let tex = device.makeTexture(descriptor: desc) else { return nil }
        let region = MTLRegionMake2D(0, 0, width, height)
        tex.replace(region: region,
                    mipmapLevel: 0,
                    withBytes: rgba.bytes,
                    bytesPerRow: width * 4)
        return tex
    }

    // MARK: Overlay profile lookup

    private func overlayUniforms() -> OverlayUniforms {
        guard selectedOverlayId != "none" else {
            return OverlayUniforms(overlayColor: .zero)
        }
        for profile in document.overlayProfiles {
            guard let id = profile["id"] as? String, id == selectedOverlayId else { continue }
            let r  = (profile["r"]       as? UInt8 ).map { Float($0) / 255.0 } ?? 0
            let g  = (profile["g"]       as? UInt8 ).map { Float($0) / 255.0 } ?? 0
            let b  = (profile["b"]       as? UInt8 ).map { Float($0) / 255.0 } ?? 0
            let op = (profile["opacity"] as? Float  ) ?? 1.0
            return OverlayUniforms(overlayColor: SIMD4(r, g, b, op))
        }
        return OverlayUniforms(overlayColor: .zero)
    }

    private func blendMode() -> String {
        for profile in document.overlayProfiles {
            if let id = profile["id"] as? String, id == selectedOverlayId,
               let mode = profile["blendMode"] as? String {
                return mode
            }
        }
        return "multiply"
    }
}

// MARK: - MTKViewDelegate

extension PDFXMetalView: MTKViewDelegate {

    nonisolated func mtkView(_ view: MTKView, drawableSizeWillChange size: CGSize) {
        // No-op: we rebuild the texture on next draw() when lastDrawableSize changes.
    }

    nonisolated func draw(in view: MTKView) {
        // MTKViewDelegate callbacks arrive on the main thread when
        // isPaused = true and enableSetNeedsDisplay = true.
        Task { @MainActor in
            self.performDraw(in: view)
        }
    }

    @MainActor
    private func performDraw(in view: MTKView) {
        guard let commandQueue,
              let drawable = view.currentDrawable,
              let renderPassDesc = view.currentRenderPassDescriptor,
              let pagePipeline,
              let vertexBuffer else { return }

        let dSize = view.drawableSize
        let w = Int(dSize.width)
        let h = Int(dSize.height)
        guard w > 0, h > 0 else { return }

        // Re-render the page if the drawable size changed or the texture is stale.
        if pageTexture == nil || dSize != lastDrawableSize {
            lastDrawableSize = dSize
            pageTexture = nil

            if let renderer = pageRenderer,
               let rgba = renderer.renderToRGBA(withWidth: w, height: h) {
                pageTexture = uploadTexture(rgba: rgba as NSData, width: w, height: h)
            }
        }

        guard let pageTexture else { return }

        guard let cmdBuf = commandQueue.makeCommandBuffer(),
              let encoder = cmdBuf.makeRenderCommandEncoder(descriptor: renderPassDesc) else {
            return
        }

        // Pass 1: draw page texture as full-screen quad.
        encoder.setRenderPipelineState(pagePipeline)
        encoder.setVertexBuffer(vertexBuffer, offset: 0, index: 0)
        encoder.setFragmentTexture(pageTexture, index: 0)
        encoder.drawPrimitives(type: .triangleStrip, vertexStart: 0, vertexCount: 4)

        // Pass 2: colour overlay (only when a profile is selected).
        var uniforms = overlayUniforms()
        if uniforms.overlayColor.w > 0 {
            let mode = blendMode()
            let overlayPipeline = (mode == "screen")
                ? overlayScreenPipeline
                : overlayMultiplyPipeline
            if let pip = overlayPipeline {
                encoder.setRenderPipelineState(pip)
                encoder.setVertexBuffer(vertexBuffer, offset: 0, index: 0)
                encoder.setFragmentTexture(pageTexture, index: 0)
                encoder.setFragmentBytes(&uniforms,
                                        length: MemoryLayout<OverlayUniforms>.stride,
                                        index: 0)
                encoder.drawPrimitives(type: .triangleStrip, vertexStart: 0, vertexCount: 4)
            }
        }

        encoder.endEncoding()
        cmdBuf.present(drawable)
        cmdBuf.commit()
    }
}
