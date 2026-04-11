# PDFXReader - Build Instructions (Phase 1)

## Quickstart (xcodegen)

1. Install xcodegen: `brew install xcodegen`
2. Install MuPDF: `brew install mupdf`
3. Download real nlohmann/json.hpp into `vendor/nlohmann/json.hpp`
4. `cd apps/macos/PDFXReader && xcodegen generate`
5. Open `PDFXReader.xcodeproj`
6. Build and run

---


## Prerequisites

| Dependency | Version | Notes |
|---|---|---|
| Xcode | 15 or later | macOS 14 SDK minimum |
| MuPDF | 1.23+ | Build from source or install via Homebrew |
| nlohmann/json | 3.11+ | Header-only; copy json.hpp into the project |
| libz | system | Ships with macOS; link via -lz |

### Getting MuPDF

Option A - Homebrew:
```
brew install mupdf-tools
```
This installs the CLI tools but not the development headers.  For the
static library + headers you need to build from source:

```
git clone --depth 1 https://git.ghostscript.com/mupdf.git
cd mupdf
make HAVE_X11=no HAVE_GLFW=no
# Output: build/release/libmupdf.a, include/mupdf/
```

Option B - use the Homebrew formula for mupdf (includes headers):
```
brew install mupdf
# Headers land at $(brew --prefix mupdf)/include/
# Library at  $(brew --prefix mupdf)/lib/libmupdf.a
```

### Getting nlohmann/json

```
brew install nlohmann-json
# Single header at $(brew --prefix nlohmann-json)/include/nlohmann/json.hpp
```
Or download json.hpp directly from
https://github.com/nlohmann/json/releases and place it under
`PDFXCore/third_party/nlohmann/json.hpp`.

---

## Creating the Xcode project

1. Open Xcode and choose File > New > Project.
2. Select "macOS > App", click Next.
3. Set:
   - Product Name: PDFXReader
   - Bundle Identifier: com.pdfxreader.PDFXReader
   - Interface: SwiftUI
   - Language: Swift
   - Uncheck "Include Tests" (add later)
4. Choose the project root as the save location:
   `apps/macos/PDFXReader/`
   (Xcode will create `PDFXReader.xcodeproj/` inside it.)

---

## Adding source files

### Swift sources (drag into the PDFXReader target)

- PDFXReaderApp.swift
- PDFXDocument.swift
- ContentView.swift
- ThumbnailSidebar.swift
- PageView.swift
- Shaders.metal

### C++ / ObjC++ sources

Create a group called "PDFXCore" and add:
- PDFXCore/PDFXContainer.h
- PDFXCore/PDFXContainer.cpp
- PDFXCore/PDFXPageRenderer.h
- PDFXCore/PDFXPageRenderer.cpp
- PDFXCore/PDFXBridge.h
- PDFXCore/PDFXBridge.mm

Make sure PDFXContainer.cpp, PDFXPageRenderer.cpp, and PDFXBridge.mm are
members of the PDFXReader target (check the Target Membership box in the
file inspector).

---

## Build settings

Open the PDFXReader target, Build Settings tab.

### Bridging header

```
SWIFT_OBJC_BRIDGING_HEADER = PDFXCore/PDFXBridge.h
```

### C++ standard

```
CLANG_CXX_LANGUAGE_STANDARD = c++17
CLANG_CXX_LIBRARY = libc++
```

### Header search paths

Add these under "Header Search Paths" (non-recursive unless noted):

```
$(SRCROOT)/PDFXCore
/path/to/mupdf/include          # adjust to your MuPDF installation
/path/to/nlohmann/include       # or $(brew --prefix nlohmann-json)/include
```

If you used Homebrew for both:
```
$(shell brew --prefix mupdf)/include
$(shell brew --prefix nlohmann-json)/include
```

### Library search paths + linker flags

Under "Other Linker Flags":

```
-lmupdf -lmupdf-third -lz -lc++
```

Under "Library Search Paths":
```
/path/to/mupdf/build/release    # or $(brew --prefix mupdf)/lib
```

Alternatively, drag `libmupdf.a` (and `libmupdf-third.a` if present) into
the Xcode project and add them to the PDFXReader target's "Frameworks and
Libraries" phase.

---

## Info.plist

Xcode 13+ projects use an auto-generated Info.plist.  To use the hand-crafted
Info.plist included in this repository:

1. Select the PDFXReader target > Build Settings.
2. Search for "Info.plist File" and set:
   ```
   INFOPLIST_FILE = PDFXReader/Info.plist
   ```
3. Set "Generate Info.plist File" to No (if present).

---

## Minimum deployment target

Set the macOS deployment target to 13.0 or later (required for
`FileDocument` with `DocumentGroup` and the Swift concurrency features used
in ThumbnailSidebar).

---

## Building

Press Cmd+B or Product > Build.

Common errors and fixes:

- `mupdf/fitz.h not found` - check Header Search Paths points at the MuPDF
  include directory.
- `nlohmann/json.hpp not found` - add the nlohmann include path to Header
  Search Paths.
- `Undefined symbol _fz_new_context` - libmupdf.a is not linked; add it to
  Other Linker Flags or drag the .a file into the project.
- Swift bridging header errors - confirm SWIFT_OBJC_BRIDGING_HEADER is set
  and points to PDFXCore/PDFXBridge.h.

---

## Phase 1 known limitations

- ZIP extraction is a stub - real archive extraction with minizip is marked
  with `// TODO: replace stub with minizip extraction` in PDFXContainer.cpp.
- No CEF, no HTML overlay, no media playback (Phase 2+).
- Reflow toggle in the toolbar is disabled and labelled "Available in a
  future version".
