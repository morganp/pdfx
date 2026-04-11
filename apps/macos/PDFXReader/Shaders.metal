#include <metal_stdlib>
using namespace metal;

// ---------------------------------------------------------------------------
// Shared types
// ---------------------------------------------------------------------------

/// Vertex input: one element per vertex from [[buffer(0)]].
/// Layout: float2 position (NDC), float2 texCoord.
struct PDFXVertexIn {
    float2 position [[attribute(0)]];
    float2 texCoord [[attribute(1)]];
};

/// Interpolated data passed from vertex to fragment shader.
struct PDFXVertexOut {
    float4 position [[position]];
    float2 texCoord;
};

/// Uniform block passed to overlay fragment shaders via [[buffer(0)]].
/// overlayColor: (r, g, b, opacity) all in [0, 1].
struct OverlayUniforms {
    float4 overlayColor;
};

// ---------------------------------------------------------------------------
// Vertex shader (shared by all passes)
// ---------------------------------------------------------------------------

/// Full-screen quad vertex shader.
/// The vertex buffer contains 4 vertices in triangle-strip order:
///   bottom-left, bottom-right, top-left, top-right
/// Each vertex is { float2 position, float2 texCoord } packed tightly.
vertex PDFXVertexOut pageVertex(
    uint                vertexID  [[vertex_id]],
    device const float* vertices  [[buffer(0)]]
) {
    // Each vertex occupies 4 floats: x, y, u, v.
    uint base = vertexID * 4;

    PDFXVertexOut out;
    out.position = float4(vertices[base], vertices[base + 1], 0.0, 1.0);
    out.texCoord = float2(vertices[base + 2], vertices[base + 3]);
    return out;
}

// ---------------------------------------------------------------------------
// Page fragment shader
// ---------------------------------------------------------------------------

/// Samples the page texture and outputs it unmodified.
/// Used for Pass 1 (the base page blit).
fragment half4 pageFragment(
    PDFXVertexOut        in          [[stage_in]],
    texture2d<half>      pageTex     [[texture(0)]]
) {
    constexpr sampler s(filter::linear, address::clamp_to_edge);
    return pageTex.sample(s, in.texCoord);
}

// ---------------------------------------------------------------------------
// Overlay - multiply blend
// ---------------------------------------------------------------------------

/// Multiply blend mode: result = pageColor * overlayColor.
/// The overlay alpha controls how strongly the effect is applied by lerping
/// between the unmodified page colour and the multiplied result.
///
///   blended = lerp(pageColor, pageColor * overlayColor.rgb, overlayColor.a)
///
/// This preserves white (multiply by 1 = no change) and darkens other areas
/// toward the overlay hue, which is the classic tinted-paper effect.
fragment half4 overlayMultiplyFragment(
    PDFXVertexOut              in         [[stage_in]],
    texture2d<half>            pageTex    [[texture(0)]],
    constant OverlayUniforms&  uniforms   [[buffer(0)]]
) {
    constexpr sampler s(filter::linear, address::clamp_to_edge);

    half4 page    = pageTex.sample(s, in.texCoord);
    half4 overlay = half4(uniforms.overlayColor);

    half3 multiplied = page.rgb * overlay.rgb;
    half3 result     = mix(page.rgb, multiplied, overlay.a);

    return half4(result, page.a);
}

// ---------------------------------------------------------------------------
// Overlay - screen blend
// ---------------------------------------------------------------------------

/// Screen blend mode: result = 1 - (1 - pageColor) * (1 - overlayColor).
/// This lightens the image toward the overlay hue.  The overlay alpha again
/// lerps between the original page and the screen-blended result.
fragment half4 overlayScreenFragment(
    PDFXVertexOut              in         [[stage_in]],
    texture2d<half>            pageTex    [[texture(0)]],
    constant OverlayUniforms&  uniforms   [[buffer(0)]]
) {
    constexpr sampler s(filter::linear, address::clamp_to_edge);

    half4 page    = pageTex.sample(s, in.texCoord);
    half4 overlay = half4(uniforms.overlayColor);

    half3 screened = 1.0h - (1.0h - page.rgb) * (1.0h - overlay.rgb);
    half3 result   = mix(page.rgb, screened, overlay.a);

    return half4(result, page.a);
}
