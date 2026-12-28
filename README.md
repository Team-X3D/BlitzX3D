<p align="center">
  <img width="1920" height="600" alt="banner" src="https://github.com/user-attachments/assets/b02c6fe2-f50d-480f-92ef-936bd5d42227" />
</p>

BlitzX3D is a community-maintained fork of Blitz3D TSS, originally based on Blitz3D. It focuses on maintaining and extending the Blitz3D engine while attempting to preserve compatibility with existing projects and libraries.

> [!WARNING]
> Old userlibs are not guaranteed to work and will not be supported.

### Support

Need help, have a question, or found a problem?

- [**Join the BlitzX3D Support Discord**](https://discord.gg/S7MXjp6ejW)
- [**Open a GitHub Issue**](https://github.com/krimbopple/BlitzX3D/issues) for bugs, feature requests, or other issues.

> **Note:** BlitzX3D is volunteer-maintained. Support is best-effort with no
> guaranteed response time

---

### Features
- DirectX 9 rendering support
- New ImGui-based IDE & Debugger replacing the legacy editors.
- Debugger runs as a separate process for better performance, and now has expandable arrays in variable trees.
- Built-in profiler with per-function timing, call counts, memory statistics, and a flame graph for identifying performance bottlenecks.
- [New scene system with commands for creating, switching, clearing, and querying scenes.](https://github.com/krimbopple/BlitzX3D/wiki/New-Commands#createscene--setscene--clearscene--getcurrentscene)
- Async texture loading, dramatically reducing boot and loading times.
- Improved rendering performance through render-state batching, draw-call sorting, brush-bucketed rendering, and faster font lookups.
- [Improved shader support, including .fx effects, runtime effect textures, and per-frame shader parameters.](https://github.com/krimbopple/BlitzX3D/wiki/New-Commands#loadeffect--setentityeffect--setbrusheffect)
- Better render-target control with SetBufferDepth and RenderEntity.
- Improved texture handling, including automatic alpha detection, animated texture grids, mipmapped filtering, cubemap fixes, and better transparency handling.
- Upgraded audio system now powered by BASS for improved compatibility, stability, and sound quality.
- "Faster than old Blitz3D" 

## Used in

| Project | Link |
|---|---|
| **SCP - Terror Hunt** | [ModDB](https://www.moddb.com/mods/scp-terror-hunt-mod) |
| **SCP - Janitorial Work** | [ModDB](https://www.moddb.com/mods/scp-janitorial-work) |
| **SCP - Chaos Containment** | [ModDB](https://www.moddb.com/mods/scp-chaos-containment) |
| **YOU ARE NOT IMPORTANT** | [ModDB](https://www.moddb.com/mods/you-are-not-important) |
| **SCP - Containment Breach Amended** | [ModDB](https://www.moddb.com/mods/scp-amended1) |
| **SCP - Containment Breach Inclemency** | [ModDB](https://www.moddb.com/mods/cb-inclemency) |
| **SCP - Treachery** | [ModDB](https://www.moddb.com/mods/treachery) |

> [!NOTE]
> The projects below use a separate fork of X3D. Issues you run into with them may not be present in BlitzX3D!

| Project | Link |
|---|---|
| **SCP - Containment Breach Multiplayer** | [Steam](https://store.steampowered.com/app/1782380/SCP_Containment_Breach_Multiplayer/) |
| **SCP - Containment Breach Ultimate Edition Reborn 1.6** | [GitHub](https://github.com/SnoeGit/scpcb-ue-my) |

## Verified & total support

| Game | Link |
|---|---|
| **Stranded II** | [Unreal Software](https://www.unrealsoftware.de/game_stranded2.php) |
| **Hard Time** | [MDickie](https://www.mdickie.com/prev_hardtime.htm) |
| **SCP - Containment Breach 1.3.12** <br><sub>Community Preservation Project</sub> | [GitHub](https://github.com/SCP-CB-CPP/scpcb/tree/bx3d) |

---

## License

Please read the applicable license files before using, modifying, or
distributing this project.

BlitzX3D contains source code derived from the original Blitz3D project, as
well as third-party components. Those portions remain licensed under their
respective original licenses and are not relicensed by BlitzX3D.

Original contributions to BlitzX3D by Chris A. (krimbopple) are licensed under
the AGPL-3.0 License (see LICENSE).


---

---

## Contributing & AI use

Contributions are welcome, but please read [CONTRIBUTING.md](CONTRIBUTING.md) first.
AI-generated PRs, issues, and descriptions are not accepted.

---

## How to Build

### Prepare

- Visual Studio Community 2022
  - Desktop development with C++
  - C++ MFC for latest v143 build tools (x86 & x64)
  - C++ ATL for latest v143 build tools (x86 & x64)
  - ASP.NET and web development
- This repo vendors [SDL3](https://github.com/libsdl-org/SDL) as a **git submodule**. After cloning, initialize it before building:
  ```sh
  git submodule update --init
  ```
  (Or clone with `git clone --recurse-submodules`.) SDL3 is linked statically, so no `SDL3.dll` needs to be shipped alongside the builds.
- `LLVM-C.dll` isn't committed, but is needed. Get it here [LLVM 21.1.8 win32](https://github.com/llvm/llvm-project/releases/download/llvmorg-21.1.8/LLVM-21.1.8-win32.exe) and copy `bin\LLVM-C.dll` to `vendor/llvm32/bin/`.
- The DirectX Shader Compiler is required too. Get it here [DXC](https://github.com/microsoft/DirectXShaderCompiler/releases/latest), copy `bin\x64\dxc.exe`, `dxcompiler.dll` and `dxil.dll` to `tools\dxc-x64`, and the x86 `dxcompiler.dll` + `dxil.dll` from the Windows SDK to `tools\dxc-x86`.

### Encryption

This public repository no longer includes the source-encryption feature. Engine builds with this feature, along with the corresponding source code, are provided exclusively to trusted developers.
If you require source encryption, please request access from [@krimbopple](https://github.com/krimbopple)

### Steps

1. Open `blitz3d.sln` in Visual Studio 2022.
2. Select the **Release**/**Debug** configuration and rebuild the entire solution.
3. All done! You can find the output files in the `_release` and `_release/bin` directories. Feel free to delete any `.pdb` and `.ilk` files.

## Properly Debugging

Because the launcher (`bblaunch`) spawns the IDE (`ide.exe`) and then exits, Visual Studio will lose the debug session by default. To debug properly:

1. Install the **Microsoft Child Process Debugging Power Tool 2022+** from the [Marketplace](https://marketplace.visualstudio.com/items?itemName=vsdbgplat.MicrosoftChildProcessDebuggingPowerTool2022).
2. In Visual Studio, go to **Debug -> Other Debug Targets -> Child Process Debugging Settings** and enable **"Enable child process debugging"**.

The debugger will now automatically attach to `ide.exe` when it launches, and you will now be able to properly debug your programs!

---

## In Memory of Mark Sibly

[Mark Sibly](https://github.com/blitz-research), the creator of Blitz3D, passed away on 12 December 2024. 🕯️
