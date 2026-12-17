# trust: project memory

Context for anyone (or any AI session) picking this project up. Update it when a decision, milestone or known gap changes.

Last updated: 2026-12-17

## Goal

A compiled language that looks like TypeScript. `trust build main.ts` produces a native binary. Fastest possible output is the priority. It should eventually suit CLI tools, servers and systems code. CLI tools come first.

## Decisions made by the user

| Topic | Decision |
|---|---|
| Syntax | All existing TypeScript syntax must be supported eventually, plus extra features |
| Dynamic features | Typed code first. `any`, `eval` and similar give "not supported yet" and come later |
| Memory | Manual, following Zig. No garbage collector, no inferred ownership |
| Freeing and temporaries | Follow Zig |
| Mixed number types | Follow Zig: lossless widening is automatic, narrowing is explicit |
| Overflow | Crash in debug, wrap in release |
| Bounds checks | `--release` keeps them, `--release-fast` removes them |
| Compiler language | C++ with our own hand-written parser (Rust with oxc was considered and dropped) |
| Backend | LLVM (Cranelift and generating C were considered and dropped) |
| First platform | macOS arm64 only |

An older "strict TypeScript subset only" rule was dropped on 2026-12-17. Do not bring it back.

## Proposed, not explicitly confirmed by the user

1. Plain TS that allocates (`a + b`, `[1, 2]`) uses a current default allocator that can be swapped for an arena. Without an arena, intermediates leak.
2. Add `defer` and `errdefer`, and also support TypeScript's own `using`.
3. Strings are UTF-16 so `.length` and indexing match TypeScript.
4. Files stay `.ts` for now. A custom extension comes with an editor plugin.

Confirm 1 to 3 before building milestone 2, since it depends on them.

## Status

- [x] **Milestone 1, core:** numbers, booleans, functions, `if`, loops, `console.log`, sized number types
- [ ] **Milestone 2, memory:** allocators, `defer`, strings, arrays, reports for leaks, double frees and use-after-free. Add array and string benchmarks against Rust
- [ ] **Milestone 3, types:** objects, interfaces, classes, closures
- [ ] **Milestone 4, full typing:** generics, unions, narrowing, errors, modules
- [ ] **Milestone 5, CLI library:** files, args, env, process. First useful release
- [ ] **Milestone 6, developer tools:** debug info, language server, formatter, test runner
- [ ] **Milestone 7, platforms:** C interop, Linux, Windows, cross-compilation
- [ ] **Milestone 8, servers:** threads, async, networking, HTTP
- [ ] **Milestone 9, ecosystem:** packages, remaining TypeScript, dynamic features
- [ ] **Milestone 10, production ready:** 1.0

`README.md` holds the full task list. Tick items there as they land. The split of milestones 6 to 10 is proposed, not confirmed by the user.

Milestone 1 builds, both examples give the expected results in debug and release, and the four benchmarks match Rust and Node output. There is no automated test suite yet. Most error messages and less common operators have not been exercised.

## Build and use

```
make
./build/trust build examples/hello.ts -o hello --release
```

Options: `-o <path>`, `--release`, `--release-fast`, `--native`. Debug is the default.

Needs Homebrew `llvm@22` at `/opt/homebrew/opt/llvm@22` and Apple clang. CMake is not used. Compiled programs target macOS 13.3 and the M1 unless `--native` is passed.

## Code layout

| Path | Role |
|---|---|
| `src/lexer.cpp` | Text to tokens |
| `src/parser.cpp`, `src/ast.hpp` | Tokens to syntax tree, with "not supported yet" errors |
| `src/checker.cpp` | Type checking, inference, number conversions, initialization order |
| `src/types.cpp` | Type names, widths, widening rules |
| `src/codegen.cpp` | Syntax tree to LLVM IR, optimization, object file |
| `src/main.cpp` | Command line and linking |
| `runtime/runtime.cpp` | Printing, string comparison, power, panics. Linked into every program |
| `lib/trust.d.ts`, `tsconfig.json` | Editor support for the new number types |
| `examples/`, `benchmarks/` | Sample programs, and matching trust and Rust benchmarks |

There is no separate typed IR yet: codegen works directly from the checked syntax tree.

## Language details already implemented

- Types: `number` (64-bit float), `number8` to `number64`, `unumber8` to `unumber64`, `float32`, `boolean`, `string`.
- Convert with `number32(x)` and similar, or `Number(x)`.
- Number literals adapt to the type around them, and it is a compile error if they do not fit.
- Integer division truncates. Integer division by zero panics in every build mode.
- `**` works only on `number` and `float32`. `>>>` is rejected on signed sized types.
- Shift amounts wrap at the type's width. `number` bitwise operators follow JavaScript's 32-bit rules.
- Recursive functions need a return type. Other return types can be inferred.
- A top-level call that could use a global before it is declared is a compile error.

## Known gaps

- `--release` and `--release-fast` are identical until arrays add bounds checks.
- Strings are UTF-8 internally and cannot be joined yet.
- No dedicated pass turns plain `number` counters into integers. Use `number32` in hot loops.
- Editors treat every sized type as `number`, so only the compiler reports missing conversions.
- `var`, `switch`, labels, template strings, arrow functions, nested functions and variables without an initial value are not supported yet.

## Benchmarks (2026-12-17, M3 Pro)

Median times. 7 runs for trust and Rust, 3 for Node. trust `--release` on LLVM 22, Rust `opt-level=3` on LLVM 23.

| Program | trust | Rust | Node |
|---|---|---|---|
| fib | 2636 ms | 2751 ms | 7538 ms |
| primes | 901 ms | 846 ms | 1409 ms |
| collatz | 1194 ms | 1194 ms | 18763 ms |
| mandelbrot | 1282 ms | 1277 ms | 1315 ms |

These cover only math, loops and calls. Nothing here tests memory allocation.

## Working rules

- No comments in code and no em dashes anywhere.
- `if`/`else` instead of ternaries. Always use braces.
- No AI credit in commits.
- Do not run, build or test unless the user asks.
