# Building the desktop reader from a source archive

Extract the complete source archive into a new directory. Run the commands
below from the directory containing `cmd`, `src`, `ext` and `translations`.
Keep the source and build directories writable.

## Prepare the tools

Install Bun and the native build tools before disconnecting. A source
archive contains the project's vendored sources, fonts, translations and
handbook inputs. It does not contain a complete compiler or operating
system SDK.

- Windows x64, Classic and NG: Visual Studio 2022 with the Desktop
  development with C++ workload, MSVC and the Windows SDK.
- Linux NG: a C++ compiler, pkg-config, and development packages for
  the desktop libraries. See the Linux dependency step in
  [the build workflow](../.github/workflows/build.yml) for the Ubuntu list.
- macOS NG: Xcode command line tools and the macOS SDK.
  See [NG build notes](../src/ng/README.md) for platform details.

## Build

On Windows, run one or both commands in PowerShell.

```powershell
bun --no-install cmd/build.ts -rel
bun --no-install cmd/ng-build.ts -rel SumatraPDF
```

Classic writes `out/rel64/SteadfastPDF.exe` and its companion files.
Keep them together. NG writes `out/win/rel/SteadfastPDF.exe`.
On Linux and macOS use the second command for NG.

For a versioned build, set `$env:STEADFASTPDF_VERSION = "1.2.3"` in
PowerShell or `export STEADFASTPDF_VERSION=1.2.3` in a POSIX shell before
building. Replace the example with the intended version. Omit the variable
for the normal development defaults. A missing Git commit ID does not
change the requested version. A malformed version still stops the build.

## Generate the handbook separately

```sh
bun --no-install cmd/gen-docs.ts
```

Open `.work/handbook/manual.shell.html` in a browser or read
`.work/handbook/manual.txt`. The desktop build generates these files
automatically. Neither a separate website checkout nor an online
translation account is needed.

## Scope

The desktop scripts look for a commit ID only when the source root
contains its own `.git` file or directory and Git is available. If no
valid ID is available they omit it. No repository initialization or
GitHub account is required. `--no-install` disables Bun's automatic
dependency installation. It is not a network sandbox.

History queries such as `bun cmd/build.ts -build-no`, repository
cleanliness checks, and CI and daily builds still use Git. The web
build can download Emscripten. Installing tools, obtaining new sources,
publishing releases and checking for updates at runtime are separate
operations.
