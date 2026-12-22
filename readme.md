# ShardScript
![ShardScript Banner](https://github.com/shardscript-lang/public-branding/blob/main/banners/ShardScript-gh-banner.png)

**ShardScript** is a compiled, strictly statically typed scripting language written in C++. It is designed to serve both as an **extensible scripting engine** embedded inside host applications (via its C++ and C APIs and loadable native libraries) and as a **standalone scripting runtime** for running scripts directly from the command line or interactive REPL.

## Example

```csharp
using stdio;

interface IGreetable
{
    public func Greet() -> string;
}

struct Person : IGreetable
{
    public Name: string;
    public Title: string?;

    public new(name: string, title: string?)
    {
        this.Name = name;
        this.Title = title;
    }

    public func Greet() -> string
    {
        prefix := this.Title ?? "Hello";
        return prefix + ", " + this.Name + "!";
    }
}

func Announce<T>(items: T[]) -> void where T : IGreetable
{
    for item in items
    {
        println(item.Greet());
    }
}

func Main() -> void
{
    defer println("Done.");

    people: Person[] = [
        new Person("Ada", "Welcome"),
        new Person("Alan", null)
    ];

    Announce(people);
}
```

## Installation

**Windows (PowerShell):**
```powershell
irm https://shardscript-lang.github.io/shardscript-info/install-shardscript.ps1 | iex
```

**Linux / macOS:**
```bash
curl -fsSL https://shardscript-lang.github.io/shardscript-info/install-shardscript.sh | sh
```

## Usage

```bash
shard program.shard                 # compile and run a script
shard -i                            # start the interactive REPL (-r / --repl)
shard --lint program.shard          # type-check without executing
shard -d program.shard              # print disassembled bytecode
shard -l path/to/lib program.shard  # load an external native library
```

## Features

- **Static typing with local inference** — explicit signatures at boundaries, `:=` inference for local bindings.
- **Types & polymorphism** — `struct`, `interface`, `enum` (including `flags`), properties, indexers, delegates, lambdas, and operator overloading.
- **Generics** — generic structs, interfaces, and functions with `where` constraints.
- **Explicit nullability** — `T?` nullable types, `??` null coalescing, and flow-based null narrowing.
- **Control flow & resource cleanup** — `for .. in` over arrays, ranges, and `IEnumerable<T>`; `defer` statements; `drop` finalizers; checked `try` / `catch` / `throw`.
- **Async / await** — `async` functions and `Task` / `Task<T>` with `await`.
- **Embeddable & extensible** — embed the engine from C++ or through the flat C API, and extend the language with native shared libraries loaded at runtime.

## Repository Layout

- `ShardScript/` — core compiler, virtual machine, and C++ / C embedding APIs.
- `ShardScript.Interpreter/` — standalone `shard` CLI runner and interactive REPL.
- `ShardScript.Framework/` — native standard libraries (`Collections`, `Linq`, `Mathlib`, `Streams`, `FileSystem`).
- `tests/` — semantic, async, library, and stress test suites.

## Building

### Build Environment (Clang)

ShardScript is built with **C++20** using **CMake** and **Ninja**, targeting **Clang** as the primary toolchain:

- **CMake** 3.25 or newer
- **Ninja**
- **Clang / LLVM** with C++20 support and **`lld`** (required for ThinLTO in Release builds)
- **Windows:** Visual Studio Build Tools (MSVC STL + Windows SDK) and `clang-cl` / `lld-link` (either via the *"C++ Clang tools for Windows"* Visual Studio component or standalone LLVM). Run CMake from an x64 Developer Command Prompt or PowerShell with `vcvars64` loaded.
- **Linux:** `clang`, `clang++`, `lld`, and C++ standard library headers (e.g. `libstdc++-dev` / `build-essential`). `llvm-profdata` is additionally needed for PGO presets.

### Commands

**Linux (Clang):**
```bash
cmake --preset linux-x64-clang-release
cmake --build --preset linux-x64-clang-release -j$(nproc)
```

**Windows (clang-cl):**
```powershell
cmake --preset windows-x64-clang-release
cmake --build --preset windows-x64-clang-release --parallel
```

Debug (`*-clang-debug`), ASan (`windows-x64-clang-asan`, `linux-x64-asan`), PGO (`*-clang-pgo`), as well as MSVC and GCC presets are defined in `CMakePresets.json`. Convenience scripts (`build_release.sh`, `build_debug.sh`, `build_release.bat`, `build_debug.bat`) are also included.

## AI Disclosure

The vast majority of the code in this repository was written and optimized by hand.

AI tools were used strictly in a supporting role for:
- profiling and performance bottleneck analysis;
- bug hunting and debugging assistance;
- testing and fuzzing;
- parts of the standard library;
- generating auxiliary tooling and utilities;
- writing documentation, comments, and summaries for headers and functions.

Core architecture, design decisions, and final optimizations are entirely human-driven.

## License

Licensed under the [Apache License 2.0](LICENSE.md).
