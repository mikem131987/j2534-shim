# j2534-shim

Lightweight J2534 shim/pass-through DLL for Windows.

What this is
- A small DLL that implements (a subset of) the J2534 API and forwards calls to a real J2534 provider DLL.
- The shim lets you present a single provider DLL filename (this shim) to software such as Consult3 while it actually forwards to another provider that talks to your hardware adapter.

How it works
- The shim reads the environment variable J2534_PROVIDER (absolute path to a real provider DLL) when first used, loads that DLL, and forwards J2534 calls.

Why this approach
- Implementing a full software-only J2534 emulator is large and hardware-dependent. A forwarding shim is simple and lets Consult3 use whatever real provider/device you have available while inserting optional logging, passthrough logic, or filtering later.

Files
- `CMakeLists.txt` — build file
- `include/j2534_stub.h` — minimal J2534 typedefs and function pointer types used by the shim
- `src/j2534_shim.cpp` — shim implementation

Building
Requirements:
- Windows with Visual Studio (MSVC) or CMake + an MSVC toolchain.

Using CMake (from "Developer Command Prompt for VS" or a PowerShell with MSVC in PATH):

    mkdir build; cd build
    cmake -G "Visual Studio 17 2022" ..
    cmake --build . --config Release

Or using the MSVC command-line (simple example):

    # open "x64 Native Tools Command Prompt" if building x64, then:
    cmake -S . -B build -A x64
    cmake --build build --config Release

Build output location
- With the Visual Studio multi-config generators the built DLL will be placed in the configuration folder, e.g. `build/Release/j2534_shim.dll` or `build/Debug/j2534_shim.dll`.
- If you use a single-config generator the output will be in the `bin`/`lib` path chosen by your toolchain; check the `CMake` build output to confirm.

Verify exports
- To confirm the shim exports the expected J2534 functions, use Microsoft's `dumpbin` (part of Visual Studio):

    dumpbin /EXPORTS build\Release\j2534_shim.dll

You should see entries for `PassThruOpen`, `PassThruClose`, `PassThruConnect`, `PassThruReadMsgs`, etc.

Notes about filenames
- Consult3 (or other software) may look for a specific provider DLL filename. You can either place `j2534_shim.dll` where the software expects to find a provider, or rename the built DLL to the provider filename that Consult3 expects.


Configuration
1. Identify a working J2534 provider DLL for your adapter (for example, a vendor-supplied provider DLL). Obtain the absolute path to that DLL (e.g. C:\Drivers\RealProvider.dll).
2. Set an environment variable `J2534_PROVIDER` pointing to that DLL. You can set it globally (System environment) or for the Consult3 process only.

From PowerShell (example):

    $env:J2534_PROVIDER = 'C:\Path\To\RealProvider.dll'

Then start Consult3 in the same shell so it inherits the env var, or set the environment permanently in System settings.

Quick test flow (recommended)
1. Build the shim (Release) and note the path to `j2534_shim.dll` (for example `build\Release\j2534_shim.dll`).
2. Make sure you have the real provider DLL path (vendor-supplied). Example: `C:\Drivers\RealProvider.dll`.
3. Set env vars and start Consult3 from the same PowerShell session (or use the helper script below):

    $env:J2534_PROVIDER = 'C:\Drivers\RealProvider.dll'
    $env:J2534_SHIM_LOG = 'C:\Temp\j2534_shim.log'    # optional
    # ensure Consult3 will load the shim DLL (copy/rename or place in expected folder)
    Start-Process 'C:\Path\To\Consult3.exe'

4. Observe activity in `%TEMP%\j2534_shim.log` (or the file you set) and with DebugView for OutputDebugString messages.

Troubleshooting
- If Consult3 fails to find the provider, confirm the DLL filename and location. If Consult3 searches for a specific name, rename `j2534_shim.dll` accordingly.
- If the shim cannot load the configured provider, it writes a failure message to debug output and the log. Verify `J2534_PROVIDER` is an absolute path and that the provider DLL can be loaded (correct bitness: x86 vs x64).
- Use `dumpbin /DEPENDENTS <provider.dll>` to confirm the provider DLL's dependencies are present on your system.

Helper script
- There's a small PowerShell helper in `tools/run-consult3.ps1` that sets up `J2534_PROVIDER` and `J2534_SHIM_LOG` and launches Consult3. See the script usage below.

Fake responses / interception
- The shim can return fake Ioctl responses (useful when you need Consult3 to see specific capabilities or values without using the real hardware provider).
- Configure fake Ioctl responses using the `J2534_SHIM_FAKE_IOCTL` environment variable. The format is a semicolon-separated list of entries:

    <IoctlID>:<hex-bytes>:<status> ; <IoctlID2>:<hex2>:<status2>

Where:
- `IoctlID` may be decimal or hex (prefixed `0x`).
- `hex-bytes` is the hex representation of the bytes to return (e.g. `010203` or `01 02 03`).
- `status` is the integer J2534 return code to return (typically `0` for success, or a negative error code).

Example (PowerShell):

    $env:J2534_SHIM_FAKE_IOCTL = '0x8001:010203:0;0x9000:FFEE:1'

This makes the shim return bytes 01 02 03 and status 0 when Ioctl ID `0x8001` is called, and return bytes FF EE and status 1 for Ioctl ID `0x9000`.

Notes
- When a fake Ioctl is configured the shim will not forward that Ioctl to the underlying provider; it returns the configured bytes and status immediately.
- The shim logs configured fake Ioctls at startup and logs each time a fake Ioctl response is returned.

Message-level fakes (Read/Write)
- You can configure message-level fake rules using a JSON file and the `J2534_SHIM_FAKE_MSGS` environment variable pointing to that file. A sample file is provided at `tools/fake_msgs.json`.
- Rules support two types: `on_write` (when a WriteMsgs matches a pattern, enqueue responses) and `periodic` (inject responses every N ms).
- Responses specify `protocol`, optional `rxstatus`, `txflags`, `delay_ms` (for on_write), and `data` (hex bytes). The shim builds PASSTHRU_MSG structs from these fields and injects them into `PassThruReadMsgs` results.

Example (PowerShell):

    $env:J2534_SHIM_FAKE_MSGS = 'C:\path\to\j2534-shim\tools\fake_msgs.json'

Notes and safety
- The shim does not implement immobilizer protocol logic — it only accepts raw message bytes you provide in the JSON and injects them. Do not share or request assistance for creating or reverse-engineering immobilizer/key programming sequences.

Usage
- Place `j2534_shim.dll` in the same folder where Consult3 expects to load a J2534 provider DLL (or rename it to the filename Consult3 expects) and ensure `J2534_PROVIDER` points at a real provider.

Logging
- The shim supports optional file logging controlled by the `J2534_SHIM_LOG` environment variable.
- If `J2534_SHIM_LOG` is set to a full path, the shim appends logs to that file. If not set, the shim writes to `%TEMP%\j2534_shim.log` by default.
- The shim always writes debug messages to the Windows debug output (use DebugView or Visual Studio Output window to see them).

Example (PowerShell):

    $env:J2534_SHIM_LOG = 'C:\Temp\j2534_shim.log'
    $env:J2534_PROVIDER = 'C:\Path\To\RealProvider.dll'
    # Start Consult3 from the same shell so it inherits the env vars

Notes and next steps
- Right now the shim simply forwards calls; there is no message manipulation. You can add logging, message filtering, translation (e.g., to a serial adapter), or fallbacks.
- The header here is intentionally minimal — for full compliance, include the official J2534 header from the spec and expand the exported functions.
- If you want a software-only implementation (no hardware provider), that is significantly more involved and requires protocol implementations (CAN, ISO9141, K-Line etc.) and is out of scope for this quick shim.

Limitations
- This shim requires a real provider DLL to do the heavy lifting. It doesn't emulate hardware by itself.

Support
- If you'd like, I can extend the shim to inject logging to a file, add a GUI to configure provider path, or implement specific Ioctl handling for Consult3. Tell me which feature to add next and I will implement it.
