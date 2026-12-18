# Viewr plan

Viewr is a fast, minimal image viewer for Windows. It copies Markr's stack, colors,
build pipeline, release process and self-updater (see `D:\repos\markr`).

## Decisions

| Question | Decision |
| --- | --- |
| Platform | Windows only. Native Win32 C++, one static EXE, no installer. |
| Rotation | Rotation is saved to the file when you leave the image or close the window. JPEG and TIFF files get their EXIF orientation tag rewritten, which is lossless and leaves the pixels untouched. PNG and BMP files are re-encoded, which is also lossless. RAW, HEIC, AVIF, WebP and GIF files rotate in the view only. |
| Animation | Animated GIF and WebP files play. A persistent "Play animations" setting in the View menu turns playback off. |
| Drag and drop | Dropping an image on the window opens it. |
| Fullscreen | F11 toggles fullscreen. Esc leaves it. |
| Updates | An About menu holds "Check for Updates..." and "About Viewr", exactly like Markr. |
| Image info | A toggle button on the bottom bar, and the I key, show an EXIF panel on the right. The image area shrinks to make room, and the image keeps its proportions. The panel's visibility is remembered. |

## Formats

| Formats | Decoder |
| --- | --- |
| JPEG, PNG, GIF, BMP, TIFF, ICO, JPEG XR, DDS | WIC (built into Windows) |
| HEIC, AVIF, JPEG XL and anything else | WIC, when the matching Microsoft extension is installed. Viewr asks WIC which extensions it can decode at startup. |
| RAW (CR2, CR3, NEF, ARW, DNG, RAF, ORF, RW2, PEF, SRW and others) | LibRaw 0.22.3, compiled in. Viewr shows the embedded full-size JPEG preview when there is one, and runs a full RAW decode only when there is not. |
| WebP, including animated WebP | libwebp 1.6.0, compiled in |

## Layout

The window has three parts:

- **The caption row.** It holds the app icon, the View and About menus, the file name with its position in the folder, and the window buttons. Its color matches the canvas.
- **The canvas.** This child window draws the image with Direct2D. A floating bar at the bottom fades in when the mouse moves. It holds previous, rotate left, fit, rotate right, next and info buttons.
- **The info panel.** This child window on the right lists file, camera and exposure data. It appears only when toggled on.

## Code layout

- `src/core/*` holds platform-neutral logic that the tests cover. That logic covers folder navigation and natural sort, view math (fit, zoom, pan and rotation), EXIF parsing and formatting, EXIF orientation rewriting, and update-version parsing.
- `src/win_*` holds the Windows layer: window, chrome, canvas, info panel, decoders, loader thread, settings and updater.
- `third_party/` holds LibRaw and libwebp. `build.ps1` compiles each into a cached static library.

## Status (2026-12-17)

Build steps 1 to 4 are done. Step 5 is done except the first release, which waits for the first push.

The workstation was locked during testing, so the screen could not be captured. These were verified through the developer snapshot (`build.ps1 -DevTools`) and posted messages:

- A JPEG with EXIF orientation 6 displays upright.
- The info panel opens, the image area shrinks, and the image refits.
- Rotate, wheel zoom around the cursor, and the swap from a screen-sized decode (3840 px) to the full decode (6000 px).
- A Canon CR2 shows its embedded preview with full camera and exposure data, and portrait CR2s come out upright.
- GIF and WebP animations play. A broken file shows an error. A tiny image sits centred at 100%. A 30,000 px panorama loads.
- Rotating a JPEG and moving on rewrites only its orientation tag.
- Full screen covers the monitor and Esc restores the window.
- The light palette, and settings saved on close.

Not yet checked by hand:

- Mouse hover on the toolbar and its labels, real Ctrl key combinations, and drag and drop.
- HEIC and AVIF files. No samples were available. Whether Windows' HEIF codec already applies the orientation is unconfirmed.
- RAW formats other than CR2 (DNG, NEF, ARW, CR3), and lossy DNGs, which LibRaw was built without JPEG support for.
- Saving rotation for TIFF, PNG and BMP files.
- Check for Updates end to end. It needs a published release.
- Moving the window between monitors with different DPI.

## Changes after 0.1.0 (2026-12-18)

- About menu: "Make Viewr the Default Image Viewer..." and "Stop Using Viewr as the Default".
- Right-click on the image: Copy Image (also Ctrl+C) and Open With.
- Info panel: a "Copy path" button, larger text, and a top border where it meets the caption.
- View modes replace the fit toggle: Default, Actual size and Fit, cycled by the toolbar button and kept for the session. Viewr starts in Fit.
- The caption shows "Viewr" in bold after the icon.

Verified: the view modes and their persistence across images, the bold caption name, the panel's border and text, Copy path, and Copy Image at full resolution. Not run: the registration itself, because it would change this machine's real file associations.

Info panel redesign: a header with the file name, a copy-path button and summary lines; the folder as a link to File Explorer; a brightness histogram; small spaced section titles on the canvas colour; an "Open in Maps" link for GPS photos; 380 px wide. Verified by capture. The folder and maps links were not clicked in testing, to avoid opening windows on the user's screen.

## Build order

1. Skeleton: scripts, window, theme, caption, WIC decode, Direct2D draw, fit.
2. Viewing: folder navigation, prefetch cache, zoom, pan, rotate, keys and mouse, fullscreen, drag and drop.
3. Formats: LibRaw, libwebp, animation, EXIF orientation, color management.
4. Info panel and rotation saving.
5. Shipping: release script, updater, ship-it skill, registration script, README, first release.
