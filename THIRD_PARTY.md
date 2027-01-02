# Third-party software and assets

The application packages the existing [Roboto Mono subset](assets/roboto-mono/RobotoMono-Regular-subset.ttf)
with its [SIL Open Font License 1.1](assets/roboto-mono/LICENSE).
The original bundled subset was supplied by [Raven at ede33eb](https://github.com/oscar-soirey/Raven/tree/ede33eb15f986766f063aadb109f3c379cd8f6ea/third_party/roboto-mono).
The GTK application has no dependency on that toolkit.

The nextgen application links the system versions of OpenSSL libcrypto,
libzstd, Fontconfig on Linux and GTK 4 with its platform dependencies. The media reader uses
GdkPixbuf, libjpeg (including libjpeg-turbo), libpng, Poppler GLib, FFmpeg and libarchive. Their licenses apply when redistributing
software built with them. The repository does not contain copies of these libraries. The Windows CI
artifact stages the UCRT64 runtime beside the executables. It includes
the toolchain notices in share/licenses and the UCRT64 package versions
in build-packages.txt.

The macOS package contains a resolved set of Homebrew libraries in
Contents/Frameworks. Contents/Resources/build-packages.txt lists the
corresponding package versions. The licenses directory includes notices
shipped at the top level of those Homebrew packages. Review redistribution
requirements for the precise build before distributing binaries externally.
