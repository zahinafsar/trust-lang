# trust

A compiled language that looks like TypeScript. `trust build main.ts` produces a native binary, with no Node and no garbage collector.

**Status:** early. Milestone 1 of 10 is done. Math, loops, functions and printing work on macOS arm64. Arrays, objects, string joining and modules do not exist yet.

## Try it

Needs Homebrew `llvm@22` and Apple clang.

```
make
./build/trust build examples/hello.ts -o hello --release
./hello
```

## Up next

In order. The first group unblocks everything after it.

1. [ ] Confirm the open decisions below
2. [ ] Automated test suite
3. [ ] Structured types in the compiler, so `T[]` and objects can be represented
4. [ ] Allocators and `defer`
5. [ ] Strings, then arrays
6. [ ] Array and string benchmarks against Rust

### Open decisions

- [ ] Plain code that allocates (`a + b`, `[1, 2]`) uses a current default allocator that can be swapped for an arena
- [ ] Add `defer` and `errdefer`, and also support TypeScript's `using`
- [ ] Strings are UTF-16, so `.length` and indexing match TypeScript (they are UTF-8 internally today)
- [ ] Add a typed IR between the checker and LLVM, or keep generating directly from the syntax tree
- [ ] How errors work: TypeScript `throw` and `catch`, Zig-style error values, or both
- [ ] How async works without a garbage collector
- [ ] License

## Roadmap

### 1. Core language (done)

- [x] Hand-written lexer and parser
- [x] Type checker with inference for variables and return types
- [x] LLVM backend that produces native macOS arm64 binaries
- [x] `number`, `boolean`, `float32`, and sized integers from `number8` to `unumber64`
- [x] String literals: printing and comparing with `===`
- [x] Automatic lossless widening, explicit narrowing with `number32(x)`
- [x] `let`, `const`, block scopes, top-level functions, recursion
- [x] `if`, `while`, `do...while`, `for`, `break`, `continue`, `return`
- [x] Arithmetic, bitwise, comparison, logical, conditional and assignment operators
- [x] `console.log` with JavaScript number formatting
- [x] Integer overflow panics in debug and wraps in release
- [x] Integer division by zero panics in every mode
- [x] Compile error when a top-level call could use a global too early
- [x] Error messages with file, line, column and a source marker
- [x] `--release`, `--release-fast` and `--native`
- [x] Math benchmarks against Rust and Node
- [x] Basic editor types in `lib/trust.d.ts`

### 2. Memory, strings and arrays

Groundwork:

- [ ] Test suite: programs with expected output, programs with expected compile errors, debug and release
- [ ] Replace the flat list of built-in types with structured types
- [ ] Resolve type names in the checker instead of the parser, so programs can define types

Memory:

- [ ] Allocator interface, general allocator, arena allocator
- [ ] Explicit allocate and free
- [ ] `defer`, `errdefer` and `using`
- [ ] Debug reports for leaks, double frees and use-after-free
- [ ] Clear panic when memory runs out
- [ ] Stack overflow detection

Strings:

- [ ] Joining, `.length`, indexing, template strings
- [ ] Common methods: `slice`, `indexOf`, `split`, `trim`, `replace`, `includes`
- [ ] Conversions between strings and numbers
- [ ] `string` ordering with `<` and `>`

Arrays:

- [ ] `T[]`, literals, indexing, `.length`, `push`, `pop`
- [ ] Fixed-size arrays and slices
- [ ] Bounds checks, removed only by `--release-fast`
- [ ] `for...of`
- [ ] Array and string benchmarks

### 3. Objects, classes and closures

- [ ] Object literals, property access and assignment
- [ ] `interface` and `type`
- [ ] Classes: fields, methods, constructors, `static`, access modifiers, getters and setters
- [ ] Inheritance, `super`, `abstract`, `implements`
- [ ] Arrow functions, nested functions, functions as values
- [ ] Closures with clear rules for who frees captured memory
- [ ] Callback array methods: `map`, `filter`, `reduce`, `forEach`, `sort`
- [ ] `enum`
- [ ] Destructuring and spread
- [ ] Optional, default and rest parameters
- [ ] `switch`, labels, `var`, comma operator, variables without an initial value

### 4. Full type system and modules

- [ ] Generics for functions, classes and interfaces, with constraints
- [ ] Unions, literal types, `null` and `undefined`
- [ ] Narrowing with `typeof`, `instanceof`, `in` and discriminated unions
- [ ] `?.`, `??`, `??=`, `&&=`, `||=` and non-null `!`
- [ ] Intersections, tuples, `readonly`, `as`, `satisfies`
- [ ] `keyof`, indexed access, mapped, conditional and template literal types
- [ ] Built-in utility types such as `Partial`, `Pick` and `Record`
- [ ] Function overloads
- [ ] `import` and `export`, multi-file builds, circular import handling
- [ ] Error handling
- [ ] Iterators and generators
- [ ] `Map` and `Set`

### 5. CLI library and first public release (0.1)

Library:

- [ ] Files, directories and paths
- [ ] Arguments, environment variables, exit codes
- [ ] stdin, stdout and stderr, buffered and streaming
- [ ] Child processes and signals
- [ ] `Math`, dates, timers, random numbers
- [ ] JSON parse and stringify
- [ ] Regular expressions

Release:

- [ ] `trust run`, `trust check`, `trust --version`
- [ ] Bundle LLVM, so users do not need Homebrew
- [ ] Signed macOS download and Homebrew formula
- [ ] CI that builds and tests every change
- [ ] Getting started guide and language reference
- [ ] At least one real CLI tool written in trust

### 6. Developer tools

- [ ] Report several errors at once instead of stopping at the first
- [ ] Warnings: unused variables, unreachable code, missing frees
- [ ] Debug info, so `lldb` shows trust source lines and variables
- [ ] Stack traces on panic
- [ ] Language server: errors, completion, hover, go to definition, rename
- [ ] VS Code extension and a custom file extension
- [ ] `trust fmt`
- [ ] `trust test`
- [ ] Profiling guide or built-in profiler support

### 7. Platforms and C interop

- [ ] Call C functions and link C libraries
- [ ] Export trust functions to C, build static and shared libraries
- [ ] C-compatible struct layout and raw pointers
- [ ] Linux x86-64 and arm64, including fully static binaries
- [ ] macOS x86-64
- [ ] Windows x86-64
- [ ] Cross-compilation
- [ ] WebAssembly

### 8. Concurrency and servers

- [ ] Threads, atomics, mutexes, channels
- [ ] Data race detection in debug
- [ ] `async`, `await`, `Promise` and an event loop
- [ ] TCP, UDP and DNS
- [ ] TLS and cryptography through a proven library, not our own
- [ ] HTTP client and server
- [ ] Server benchmarks against Rust, Go and Node

### 9. Packages and remaining TypeScript

- [ ] Project file, dependencies, lockfile with checksums
- [ ] Package registry or Git-based packages
- [ ] Incremental and parallel builds
- [ ] Decorators, namespaces, `bigint`, symbols, tagged templates
- [ ] `any`, `unknown`, dynamic objects and runtime type information
- [ ] Decide what to do about `eval` and npm packages
- [ ] Run the TypeScript conformance tests and publish the pass rate

### 10. Production ready (1.0)

Speed:

- [ ] Turn plain `number` counters into integers automatically
- [ ] Link-time and profile-guided optimization
- [ ] SIMD types
- [ ] Track run time, compile time and binary size on every change

Reliability:

- [ ] Fuzz the lexer, parser and checker
- [ ] Fuzz generated programs by comparing debug, release and Node results
- [ ] Run the runtime and compiler under address and undefined behavior sanitizers
- [ ] No known wrong-code bugs
- [ ] Several real programs running in production for months

Stability:

- [ ] Written language specification
- [ ] Versioning and compatibility promise
- [ ] Complete standard library documentation
- [ ] Security policy and a way to report vulnerabilities
- [ ] Reproducible, signed releases for every supported platform
- [ ] Contributor guide, issue templates and changelog

## What production ready means

All of these must be true before 1.0:

- Typed TypeScript works, and anything unsupported gives a clear error, never a wrong result
- Speed stays close to Rust on math, memory, string and server benchmarks
- macOS and Linux are fully supported and tested on every change
- Debugger, editor, formatter, tests and packages all work
- Code written for 1.0 keeps compiling on every 1.x release

## Known gaps today

- There are no automated tests. The examples and benchmarks were checked by hand, and less common operators have not been exercised
- `--release` and `--release-fast` behave the same until arrays exist
- Only one input file per build
- Editors treat sized types as plain `number`, so only the compiler reports missing conversions
- Plain `number` is always a 64-bit float. Use `number32` in hot loops

Design decisions, code layout and benchmark numbers are in [memory.md](memory.md).
