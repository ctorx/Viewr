# Third-party notices

Viewr includes the following third-party software. Each component's full
license text is in its folder under `third_party\`.

| Component | Version | Used for | License |
| --- | --- | --- | --- |
| [LibRaw](https://www.libraw.org/) | 0.22.3 | Camera RAW decoding | CDDL 1.0 (chosen from LGPL 2.1 / CDDL 1.0), see `third_party\libraw\LICENSE.CDDL` |
| [libwebp](https://chromium.googlesource.com/webm/libwebp) | 1.6.0 (decoder and demuxer only) | WebP decoding | BSD 3-Clause, see `third_party\libwebp\COPYING` and `PATENTS` |
| [Codicons](https://github.com/microsoft/vscode-codicons) | as shipped with Markr | Toolbar icons (`assets\codicon.ttf`) | CC BY 4.0, Copyright Microsoft Corporation |

LibRaw's source is included unmodified apart from removing three unused
alternative source files (`postprocessing_ph.cpp`, `preprocessing_ph.cpp`,
`write_ph.cpp`) and its build files. libwebp's encoder and muxer sources and
its build files were removed; the remaining files are unmodified.
