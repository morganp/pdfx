#import "PDFXBridge.h"

#include "PDFXContainer.h"
#include "PDFXPageRenderer.h"

#include <memory>
#include <stdexcept>

// ---------------------------------------------------------------------------
// Error domain
// ---------------------------------------------------------------------------

static NSString* const PDFXErrorDomain = @"com.pdfxreader.PDFXErrorDomain";

static NSError* errorFromException(const std::exception& e) {
    NSString* msg = [NSString stringWithUTF8String:e.what()];
    return [NSError errorWithDomain:PDFXErrorDomain
                               code:1
                           userInfo:@{ NSLocalizedDescriptionKey: msg }];
}

// ---------------------------------------------------------------------------
// PDFXDocumentBridge - private extension
// ---------------------------------------------------------------------------

@interface PDFXDocumentBridge () {
    // Using void* to avoid polluting the header with C++ types.
    // The pointer owns a heap-allocated pdfx::PDFXContainer.
    std::unique_ptr<pdfx::PDFXContainer> _container;
}
@end

@implementation PDFXDocumentBridge

- (nullable instancetype)initWithPath:(NSString*)path
                                error:(NSError* _Nullable __autoreleasing*)error {
    self = [super init];
    if (!self) return nil;

    try {
        _container = pdfx::PDFXContainer::open(path.UTF8String);
    } catch (const std::exception& e) {
        if (error) *error = errorFromException(e);
        return nil;
    }

    return self;
}

- (nullable instancetype)initWithPDFPath:(NSString*)path
                                   error:(NSError* _Nullable __autoreleasing*)error {
    self = [super init];
    if (!self) return nil;

    try {
        _container = pdfx::PDFXContainer::openPDF(path.UTF8String);
    } catch (const std::exception& e) {
        if (error) *error = errorFromException(e);
        return nil;
    }

    return self;
}

- (NSInteger)pageCount {
    if (!_container) return 0;
    return static_cast<NSInteger>(_container->pageCount());
}

- (CGSize)pageSizeAtIndex:(NSInteger)index {
    if (!_container) return CGSizeZero;
    try {
        pdfx::PDFXContainer::PageInfo info =
            _container->pageInfo(static_cast<int>(index));
        return CGSizeMake(info.widthPt, info.heightPt);
    } catch (...) {
        return CGSizeZero;
    }
}

- (nullable NSString*)vectorContentPathAtIndex:(NSInteger)index {
    if (!_container) return nil;
    try {
        pdfx::PDFXContainer::PageInfo info =
            _container->pageInfo(static_cast<int>(index));
        return [NSString stringWithUTF8String:info.vectorContentPath.c_str()];
    } catch (...) {
        return nil;
    }
}

- (NSInteger)pageIndexAtIndex:(NSInteger)index {
    if (!_container) return 0;
    try {
        pdfx::PDFXContainer::PageInfo info =
            _container->pageInfo(static_cast<int>(index));
        return static_cast<NSInteger>(info.pageIndex);
    } catch (...) {
        return 0;
    }
}

- (NSArray<NSDictionary<NSString*, id>*>*)overlayProfiles {
    if (!_container) return @[];

    std::vector<pdfx::PDFXContainer::OverlayProfile> profiles =
        _container->overlayProfiles();

    NSMutableArray* result = [NSMutableArray arrayWithCapacity:profiles.size()];
    for (const auto& p : profiles) {
        NSDictionary* dict = @{
            @"id"        : [NSString stringWithUTF8String:p.id.c_str()],
            @"name"      : [NSString stringWithUTF8String:p.name.c_str()],
            @"r"         : @(p.r),
            @"g"         : @(p.g),
            @"b"         : @(p.b),
            @"opacity"   : @(p.opacity),
            @"blendMode" : [NSString stringWithUTF8String:p.blendMode.c_str()],
        };
        [result addObject:dict];
    }
    return [result copy];
}

@end

// ---------------------------------------------------------------------------
// PDFXPageRendererBridge - private extension
// ---------------------------------------------------------------------------

@interface PDFXPageRendererBridge () {
    std::unique_ptr<pdfx::PDFXPageRenderer> _renderer;
}
@end

@implementation PDFXPageRendererBridge

- (nullable instancetype)initWithPDFStreamPath:(NSString*)path
                                     pageIndex:(NSInteger)pageIndex
                                         error:(NSError* _Nullable __autoreleasing*)error {
    self = [super init];
    if (!self) return nil;

    try {
        _renderer = std::make_unique<pdfx::PDFXPageRenderer>(
            std::string(path.UTF8String),
            static_cast<int>(pageIndex));
    } catch (const std::exception& e) {
        if (error) *error = errorFromException(e);
        return nil;
    }

    return self;
}

- (nullable NSData*)renderToRGBAWithWidth:(NSInteger)width
                                   height:(NSInteger)height {
    if (!_renderer) return nil;

    try {
        pdfx::PDFXPageRenderer::RenderResult result =
            _renderer->render(static_cast<int>(width),
                              static_cast<int>(height));

        // Copy the RGBA bytes into an NSData (immutable, ref-counted).
        return [NSData dataWithBytes:result.rgba.data()
                              length:result.rgba.size()];
    } catch (const std::exception& e) {
        NSLog(@"[PDFXPageRendererBridge] renderToRGBA failed: %s", e.what());
        return nil;
    }
}

- (CGSize)pageSize {
    if (!_renderer) return CGSizeZero;
    return CGSizeMake(_renderer->pageWidthPt(), _renderer->pageHeightPt());
}

@end
