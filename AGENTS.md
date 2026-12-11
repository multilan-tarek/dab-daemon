# DAB Daemon instructions

These rules apply to the entire repository, including tests and new files.

## Scope and project structure

- Keep changes within the requested task and preserve existing local changes.
  Inspect the current implementation before adding a replacement or abstraction.
- Keep the existing layout: daemon coordination and D-Bus in `src/handler/`,
  receiver and shared helpers in `src/helper/`, decoding in `src/decoder/`,
  encoding in `src/encoder/`, and configuration in `src/config/`.
- Keep matching `.h` and `.cpp` files in the same directory. Put tests in
  `tests/`, the Python demo in `tools/`, and focused documentation in `docs/`.
  Create directories only when needed.
- Use C++20 and the existing CMake build. Preserve the executable and target
  name `dab_deamon`, including its current spelling.
- Keep optional features behind the existing `DAB_ENABLE_*` flags. Changes
  must also compile with the affected features disabled.
- Keep build output separate from source files. Do not include generated files,
  IDE settings, Python caches, runtime data or hardware backups in changes.

## Language and naming

- Write identifiers, code comments and technical log messages in English.
- Use `snake_case` for directories, filenames, functions, methods, parameters
  and variables. C++ headers use `.h`; implementations use `.cpp`.
- Use PascalCase for classes, structures and type names. Preserve established
  technical abbreviations such as `DBus`, `FIC`, `SPI` and `TPEG`.
- Members also use `snake_case`, without `m_` or a trailing underscore.
  Distinguish shadowing parameters with `this->member = member;`.
- Use `UPPER_SNAKE_CASE` for macros, enum values and named protocol/ID constants.
  Local `const` and `constexpr` variables remain in `snake_case`.
- Preserve existing public names and protocol identifiers. Do not rename
  unrelated code merely to enforce a naming convention.

## C++ formatting

- Apply these rules to every C++ change, including tests and small fixes.
  Preserve the surrounding style where it does not conflict with these rules;
  avoid broad reformatting of unrelated code.
- Use four spaces per indentation level and no tabs.
- Write one statement per line. Do not compress assignments, calls or control
  statements onto a single line separated by semicolons.
- Put opening braces on the same line as the class, function or control
  statement. Write `else` as `} else {`.
- Put a space after `if`, `for`, `while` and `switch`, but not between a
  function name and `(`. Surround binary operators and assignments with spaces.
- Bind pointers and references to the name: `TunerHandler *tuner`,
  `const std::string &text`, `auto *buffer`.
- Write range-based loops as `for (const auto &entry: entries) {`.
- Align `public:`, `protected:` and `private:` with the class declaration;
  indent their contents by four spaces.
- Indent `case` and `default` one level inside `switch`, and their statements
  one additional level.
- Short guard clauses may be written as
  `if (data == nullptr || length == 0) return false;`.
  Use braces for multiline or more complex branches.
- Separate logical groups with blank lines. Leave a blank line between method
  definitions and between method declarations in headers.
- Break long calls and initializers by meaning, with one argument or field per
  line, indented by four spaces, and the closing delimiter on its own line.
  Do not impose a fixed 80-character limit.
- Keep preprocessor directives at the start of the line.
- Use the repository-local `.clang-format` (clang-format 23 or compatible).
  Keep grouped lookup-table rows readable and wrap long calls by logical argument.
  D-Bus vtable regions marked `clang-format off` retain explicit layout; review
  their indentation, names and logical blank lines manually.
- `.clang-format-ignore` preserves the third-party Reed-Solomon implementation
  and its reference fixtures. Preserve their existing C style.
- Do not copy formatter or analysis configurations from other projects without
  checking them against these conventions.

## Headers and classes

- Use classic include guards. Preserve existing guard names; use a
  project-specific name for new headers, such as `DAB_DAEMON_TUNER_HELPER_H`,
  ending with `#endif //DAB_DAEMON_TUNER_HELPER_H`.
- A `.cpp` normally starts with its matching header. Include project headers
  with `"..."` and standard/library headers with `<...>`. Preserve local
  include grouping rather than sorting unrelated includes.
- Include required headers directly and use suitable forward declarations.
- Declare class interfaces in headers and implement substantial methods in
  the matching `.cpp`. Short methods and templates may remain in headers.
- Use simple structures with direct fields where appropriate. Do not add
  mechanical getters and setters for every field.
- Use `= default`, `= delete`, `explicit`, `override` and `[[nodiscard]]`
  where they fit the interface.
- Preserve appropriate existing uses of `typedef`, unscoped enums and named
  constant namespaces. Do not introduce global `using namespace std;`.
- Preserve existing attribution and license comments. Do not invent author
  names, creation dates or generated file headers.

## Types and implementation

- Use explicit-width types such as `uint8_t`, `uint16_t` and `uint32_t` for
  protocol fields and binary data. Choose suitable types for sizes and lengths.
- Use `const` for unchanged values and `const auto` when the type is clear.
  Prefer explicit types at protocol boundaries and other type-sensitive sites.
- Pass larger input values as `const T &`; use non-owning views such as
  `std::span<const uint8_t>` where appropriate.
- Use `std::array` for fixed-size data, `std::vector` for variable lists,
  `std::optional` for absent values and `std::function` for suitable callbacks.
- Initialize members with meaningful defaults, such as `= 0`, `= false` and
  `= nullptr`. Handle optional values explicitly.
- Prefer `static_cast`; limit `reinterpret_cast` to necessary binary or C API
  boundaries. Preserve the existing style of C sources and third-party code.
- Check invalid states early and return promptly. Preserve existing return
  conventions and logging; do not add an exception or logging layer for style.
- Make resource ownership and lifetime clear. Prefer suitable RAII and smart
  pointers; the presence of raw pointers does not require manual ownership.
- Use multiline aggregates with designated initializers where appropriate.
  Prefer direct implementations and existing helpers over speculative abstractions.

## Daemon and integration behaviour

- Preserve the public D-Bus contract, including interface names, object paths,
  signatures and property notifications. Update [the API](docs/dbus-api.md)
  and [data types](docs/dbus-types.md) when changing the contract.
- Use `sdbus-c++` and the existing session-bus integration. Keep blocking USB,
  tuning and recovery work off the D-Bus event thread; use the existing command
  queue and bounded operations.
- Preserve encoded audio output: AAC uses LOAS/LATM and MP2 uses MPEG Layer II.
  Report the codec through `AudioCodec`; PCM decoding and playback belong to the client.
- Keep receiver processing efficient. Avoid unnecessary polling, allocations,
  copies, disk access and logging in receiver hot paths. Keep SPI processing
  and logo-cache work on their existing worker path.
- Keep realtime scheduling confined to the receiver thread. Preserve runtime
  configuration, operating-system fallbacks and effective-setting diagnostics.
- Handle hotplug, disconnection, recovery, standby and shutdown across the
  complete lifecycle. Cancel pending operations, wake waiting threads and
  release owned resources without stale callbacks or duplicate workers.
- Keep receiver standby, application state and system power management separate.
  Do not add system shutdown or bench power control to receiver operations.

## Markdown conventions

- Write user-facing Markdown in concise English.
- Keep READMEs as short entry points: purpose, key features, working commands
  and links. Keep detailed references in focused documents under `docs/`.
- Use consistent headings where relevant: Features, Build and run, Usage,
  Configuration, API, Tests.
- Prefer commands, short lists and compact tables. Keep prose paragraphs to
  two or three sentences; omit explanations of obvious names and buttons.
- Document options, defaults, units, limits and behaviour needed to use or
  integrate the project. Preserve API formats, ownership rules and hardware
  constraints.
- Omit development history, exhaustive test-case lists, benchmark narratives,
  repeated caveats and implementation details without practical value.
- Keep each fact in one place and link to it. Use portable repository-relative
  links and paths instead of machine-specific absolute paths.
- Use fenced code blocks with a language identifier. Leave blank lines around
  headings, lists and code blocks. Check examples and local links after edits.

## Validation

- Before handing off C++ changes, check names, `const`, formatting, logical
  blank lines, method separation and header/implementation boundaries against
  these rules. A passing build does not replace the style review.
- Check C++ formatting, including tests, from the repository root:

  ```sh
  rg --files src tests -g '*.h' -g '*.cpp' -0 | xargs -0 clang-format --dry-run --Werror
  ```

- Use the existing build and test paths. For a separate local build directory:

  ```sh
  cmake -S . -B /tmp/dab-daemon-build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
  cmake --build /tmp/dab-daemon-build --parallel
  ctest --test-dir /tmp/dab-daemon-build --output-on-failure
  ```

- Run tests relevant to the change, including affected disabled-feature builds
  and error/recovery paths. Use existing regression tests and fixtures; add
  focused tests for changed behaviour where needed.
- Run D-Bus integration tests on a private session bus using the existing
  fixtures and mocked USB operations. Use physical receivers only when the
  user has selected hardware testing for the task.
- Distinguish source findings, mock tests, emulator observations and physical
  measurements. Report failed or missing checks; do not claim a build, test or
  hardware result that was not actually obtained.
- Documentation-only changes do not require a build. Check Markdown, commands
  and links, and review the diff for unrelated changes.
