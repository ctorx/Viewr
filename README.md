# Viewr

A fast, minimal image viewer for Windows, in the spirit of Windows Photo Viewer:
next and previous, rotate, zoom and fit, and nothing else. It is a single
self-contained `Viewr.exe` of about 2 MB, with no installer and no runtime.

## Features

- **Formats.** JPEG, PNG, GIF, BMP, TIFF, ICO, JPEG XR and DDS through Windows
  Imaging Component (WIC). Camera RAW files (CR2, CR3, NEF, ARW, DNG, RAF, ORF,
  RW2, PEF, SRW and more) through the bundled LibRaw. WebP, including animated
  WebP, through the bundled libwebp. HEIC, AVIF, JPEG XL and any other format
  open when the matching Microsoft codec extension is installed, because Viewr
  asks WIC which formats it can decode.
- **Speed.** The window appears before the image is decoded. Images decode on
  background threads at screen size first, and the full resolution follows only
  when you zoom in. The next two and the previous image are decoded ahead of
  time, so stepping through a folder is instant. RAW files show their embedded
  full-size JPEG preview, which takes milliseconds, instead of developing the
  sensor data. Direct2D draws on the GPU, so zoom and pan cost nothing.
- **Correct pictures.** Viewr applies the EXIF orientation and converts embedded
  colour profiles to sRGB.
- **Animation.** GIF and WebP animations play. **View → Play Animations** turns
  playback off, and the setting is remembered.
- **View modes.** The toolbar's mode button cycles three ways of sizing each
  image: **Default** shrinks large images to fit and keeps small ones at actual
  size, **Actual size** always shows one image pixel per screen pixel, and
  **Fit** always fills the window, enlarging small images too. The mode stays
  for every image until you change it or close Viewr. Viewr opens in **Fit**.
- **Image info.** The info button on the toolbar, or `I`, opens a panel on the
  right. It leads with the file name and a short summary (size, megapixels,
  format, date), then the folder as a link that shows the file in File
  Explorer, a brightness histogram, and the camera, exposure and details
  sections. Photos with GPS data get an **Open in Maps** link. The copy button
  beside the name copies the file's full path. The image area shrinks to make
  room and the image keeps its proportions.
- **Right-click menu.** Right-clicking the image offers **Copy Image**, which
  copies it at full resolution and turned the way it is shown, **Open
  With...**, which opens the Windows app picker, and **Delete**.
- **Delete.** The red X at the right end of the toolbar, `Delete`, or the
  right-click menu sends the image to the Recycle Bin, and the next image takes
  its place. Windows asks first only when the Recycle Bin's "Display delete
  confirmation dialog" setting is on, the same as in File Explorer.
- **Saved rotation.** Rotating a JPEG or TIFF rewrites its EXIF orientation tag,
  which is lossless and leaves the pixels untouched. Rotating a PNG or BMP
  re-encodes it, which is also lossless. The file is written when you move to
  another image or close the window, through a temporary file and an atomic
  swap. RAW, HEIC, AVIF, WebP and GIF files rotate in the view only, and Viewr
  says so the first time you rotate one.
- **Theme.** Viewr follows the Windows light or dark setting, live. The colours
  are Markr's window chrome palette.
- **Updates.** **About → Check for Updates** finds the latest GitHub release,
  downloads it, swaps the executable and restarts on the same image.

## Usage

| Action | How |
| --- | --- |
| Open an image | Open it from File Explorer, drop it on the window, or pass its path on the command line |
| Next / previous | `Right` / `Left`, `Page Down` / `Page Up`, the mouse's forward/back buttons, or the toolbar arrows. The folder wraps around |
| First / last | `Home` / `End` |
| Rotate | `Ctrl+.` clockwise, `Ctrl+,` counter-clockwise, or the toolbar |
| Zoom | Mouse wheel (around the cursor), `Ctrl+=` / `Ctrl+-` |
| Change the view mode | The toolbar's mode button: Fit (the starting mode), then Default, then Actual size |
| Return to the mode's size | `Ctrl+0` |
| Copy the image | `Ctrl+C`, or right-click the image |
| Print | `Ctrl+P`, or **File → Print...**. Viewr's print dialog, laid out like Windows 11's, has Windows Photo Viewer's options: printer, paper size, quality and paper type, a page preview, layouts (full page, 4×6, 5×7, 8×10, 3.5×5, wallet, contact sheet), copies of each, a "Fit picture to frame" switch, and More settings for the printer's own options |
| Exit | **File → Exit** |
| Open in another app | Right-click the image, then **Open With...** |
| Delete (to the Recycle Bin) | `Delete`, the toolbar's red X, or right-click the image |
| Pan | Drag the image when it is larger than the window |
| Image info | `I`, or the toolbar's info button |
| Full screen | `F11`. `Esc` leaves it |
| Make Viewr the default | **About → Make Viewr the Default Image Viewer...** (**Stop Using Viewr as the Default** undoes it) |
| Menus | `Alt+F` (File), `Alt+V` (View), `Alt+A` (About), `F10` |

The toolbar fades in when the mouse moves over the image and fades out after
two seconds.

## Installing

1. Download `Viewr.exe` from the latest
   [release](https://github.com/ctorx/Viewr/releases) into a folder of your
   choice, such as `C:\Tools\Viewr`.
2. Run it and choose **About → Make Viewr the Default Image Viewer...**. It
   makes Viewr the default app for photos and RAW files (per user, no admin
   rights needed), adds "Open with Viewr" to the right-click menu of images, and
   adds a Start Menu shortcut. It then offers to open Windows Settings, where
   you can confirm any type Windows kept on its earlier app.

The release also carries `register-viewr.ps1`, which does the same from a
script. Pass `-Extensions .jpg,.png` to take over only some types, or
`-Unregister` to undo everything.

## Building

Requires Visual Studio (or the Build Tools) with **Desktop development with C++**.
No other dependencies: LibRaw and libwebp are vendored in `third_party\`.

```powershell
.\build.ps1                    # run the tests, then build build\Viewr.exe
.\build.ps1 -SkipTests         # build only
.\build.ps1 -DebugBuild        # unoptimised build with debug info
.\build.ps1 -CleanLibs         # also rebuild LibRaw and libwebp
.\build.ps1 -Output C:\Tools\Viewr.exe -Run
```

The first build compiles LibRaw and libwebp into `build\libs` (about a minute).
Later builds reuse them and compile only Viewr's own sources. The script links
the C runtime statically and embeds the manifest, so the result is one portable
file.

## Releasing

The version lives in `src\version.h`. The `/ship-it` skill does all of the
steps below in one go. To release by hand:

1. Bump `VIEWR_VERSION_MAJOR` / `_MINOR` / `_PATCH` and `VIEWR_VERSION_TEXT`.
2. Commit and push.
3. Run `.\scripts\release.ps1`. It builds (tests included), tags `v<version>`,
   and creates a GitHub release with `Viewr.exe` and `register-viewr.ps1`
   attached, using the GitHub CLI (`gh`). `-DryRun` builds and checks without
   publishing. `-Notes "..."` replaces the generated release notes.

Running copies find the release through **About → Check for Updates**.

## Testing

```powershell
.\test\run-tests.ps1           # all suites
.\test\run-tests.ps1 -Filter Exif
```

The logic in `src\core` is free of Windows, so the suite drives it directly:
folder order and navigation, the view geometry (fit, zoom around a point, pan
limits, rotation), EXIF parsing and formatting, the lossless orientation
rewrite, and the update check.

### Checking the drawing without a screen

`.\build.ps1 -DevTools` adds a developer-only hook: sending the registered window
message `ViewrSnapshot` to the canvas window renders the view off-screen into
the PNG named by the `VIEWR_SNAPSHOT_PATH` environment variable. This works
where the screen cannot be captured, such as a locked workstation. Release
builds never include it.

## Layout of the source

| Path | What it holds |
| --- | --- |
| `src\core\folder.*` | Supported extensions, Explorer-style natural sort, wrap-around stepping |
| `src\core\view_math.*` | View modes, zoom, pan, rotation, EXIF orientation arithmetic and pixel turning |
| `src\core\exif.*` | EXIF reading and formatting, JPEG/PNG EXIF location, lossless orientation rewrite |
| `src\core\update_check.*` | GitHub release JSON parsing and version comparison |
| `src\decode.*` | WIC, LibRaw and libwebp decoding to premultiplied BGRA, colour management, animation frames |
| `src\loader.*` | The two background decode threads and their job queue |
| `src\rotate_save.*` | Writing a rotation back to the file |
| `src\win_app.*` | The main window: navigation, decode cache and prefetch, keys, menus, full screen, updates |
| `src\win_canvas.*` | The Direct2D image view and the floating toolbar |
| `src\win_info.*` | The image info panel |
| `src\win_chrome.*` | The custom caption with the app name and inline menus |
| `src\win_clipboard.*` | Copying text and images to the clipboard |
| `src\core\print_layout.*` | Print layouts: picture placement, cropping and page counts |
| `src\win_printer.*` | Printers, their paper, quality and paper type options, and drawing pages |
| `src\win_print_dialog.*` | The print dialog |
| `src\win_register.*` | Making Viewr the default image viewer from the About menu |
| `src\win_theme.*`, `src\win_settings.*`, `src\win_update.*` | Palette and dark mode, saved settings, the self-updater |

## Credits

See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
