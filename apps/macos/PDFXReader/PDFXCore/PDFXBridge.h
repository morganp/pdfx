#ifndef PDFX_BRIDGE_H
#define PDFX_BRIDGE_H

#import <Foundation/Foundation.h>
#import <CoreGraphics/CoreGraphics.h>

NS_ASSUME_NONNULL_BEGIN

// ---------------------------------------------------------------------------
// PDFXDocumentBridge
//
// Objective-C wrapper around pdfx::PDFXContainer. Import this header into
// Swift via the project's bridging header to drive the C++ core from Swift.
// ---------------------------------------------------------------------------
@interface PDFXDocumentBridge : NSObject

/// Opens a .pdfx archive at path.
/// Returns nil and populates error on failure.
- (nullable instancetype)initWithPath:(NSString*)path
                                error:(NSError* _Nullable __autoreleasing*)error;

/// Opens a plain .pdf file at path.
/// Returns nil and populates error on failure.
- (nullable instancetype)initWithPDFPath:(NSString*)path
                                   error:(NSError* _Nullable __autoreleasing*)error;

/// Total number of pages in the document spine.
@property (readonly) NSInteger pageCount;

/// Returns the PDF point size (width, height) of the page at the given index.
/// Returns CGSizeZero if the index is out of range.
- (CGSize)pageSizeAtIndex:(NSInteger)index;

/// Returns the absolute filesystem path to the PDF for the page at the given
/// index.  Pass this to PDFXPageRendererBridge along with -pageIndexAtIndex:.
/// Returns nil if the index is out of range.
- (nullable NSString*)vectorContentPathAtIndex:(NSInteger)index;

/// Returns the 0-based page index within the PDF file for the given spine index.
/// For .pdfx documents each spine entry is a single-page stream so this is
/// always 0.  For plain PDF documents it equals the spine index.
- (NSInteger)pageIndexAtIndex:(NSInteger)index;

/// Returns an array of overlay-profile dictionaries, each with keys:
///   "id"        : NSString
///   "name"      : NSString
///   "r"         : NSNumber (uint8)
///   "g"         : NSNumber (uint8)
///   "b"         : NSNumber (uint8)
///   "opacity"   : NSNumber (float)
///   "blendMode" : NSString ("multiply" | "screen" | "normal")
- (NSArray<NSDictionary<NSString*, id>*>*)overlayProfiles;

@end

// ---------------------------------------------------------------------------
// PDFXPageRendererBridge
//
// Objective-C wrapper around pdfx::PDFXPageRenderer. One instance per page;
// create it with the path returned by -vectorContentPathAtIndex:.
// ---------------------------------------------------------------------------
@interface PDFXPageRendererBridge : NSObject

/// Opens the PDF at pdfStreamPath and targets the page at pageIndex (0-based).
/// Use pageIndex 0 for single-page PDF streams extracted from a .pdfx container.
/// Returns nil and populates error on failure.
- (nullable instancetype)initWithPDFStreamPath:(NSString*)path
                                     pageIndex:(NSInteger)pageIndex
                                         error:(NSError* _Nullable __autoreleasing*)error;

/// Rasterises the page to a flat RGBA byte buffer at the given pixel dimensions.
/// The returned NSData contains targetWidth * targetHeight * 4 bytes (R G B A).
/// Returns nil on failure; does not populate an error in this release - check
/// the console for diagnostic messages.
- (nullable NSData*)renderToRGBAWithWidth:(NSInteger)width
                                   height:(NSInteger)height;

/// The PDF point size of this page (width, height).
- (CGSize)pageSize;

@end

NS_ASSUME_NONNULL_END

#endif // PDFX_BRIDGE_H
