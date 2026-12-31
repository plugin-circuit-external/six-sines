# Six Sines as a WCLAP

Branch `wclap`, based on upstream `9d26bbd` ("Start a voice's first note from silence when a mono chord retriggers
it", the commit before #423). That is the newest upstream commit whose parameters match the catalog's openDAW build
exactly (2,591 ids, same names, defaults and ranges); #423 adds Engine Block Size and Force Sample Rate. Builds the
DSP (no GUI) with wasi-sdk 34 in two variants from the same sources:

- threaded (`cmake/wasi-sdk-threads.cmake`, `wasm32-wasip1-threads`): shared imported memory, wasi-threads, the
  thread-attach shim, so a host can run `process` on its own instance;
- single-threaded (`cmake/wasi-sdk-single.cmake`, `wasm32-wasip1`): non-shared memory, for web hosts without
  cross-origin isolation.

## Build

```
cmake -B build/wasi -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_TOOLCHAIN_FILE=cmake/wasi-sdk-threads.cmake -DWASI_SDK_PREFIX=/path/to/wasi-sdk-34.0 \
      -DCOPY_AFTER_BUILD=OFF
ninja -C build/wasi six-sines_wclap
# single-threaded: -B build/wasi-st -DCMAKE_TOOLCHAIN_FILE=cmake/wasi-sdk-single.cmake
```

Outputs, per build directory:

- `six-sines_assets/six-sines.wclap/`: `module.wasm` (no DWARF), `factory_patches/<category>/*.sxsnp` (216),
  `LICENSE.md`, `LICENSE_GPL3`;
- `six-sines_assets/six-sines.wclap.tar.gz`: that folder, with `six-sines.wclap/` at the top;
- `six-sines_debug/module.wasm`: the same module with DWARF (same code; the bundle's copy is `llvm-strip
  --strip-debug`ed).

One factory patch is named `...And Jack Had A Groove!.sxsnp`: packing with an `--exclude=".*"` pattern drops it.

The wasi-sdk install must contain the empty directory `share/wasi-sysroot/include/c++/v1`. It is in the release
tarball, but extractors that drop empty directories lose it, and without it clang finds no libc++ headers at all
(clang only adds the per-target `eh`/`noeh` libc++ include paths when it finds a version under `include/c++/`).

## Module shape

- Compile: `--target=wasm32-wasip1-threads -pthread` (threaded) or `--target=wasm32-wasip1` (single),
  `-msimd128 -ffp-contract=off -fwasm-exceptions -mllvm -wasm-use-legacy-eh=false -O3 -g`,
  `-DSIMDE_FLOAT16_API=SIMDE_FLOAT16_API_PORTABLE`. No `-ffast-math`, no relaxed SIMD.
- Link: `-fwasm-exceptions -lunwind -mexec-model=reactor
  -Wl,--max-memory=2147483648,--export-table,--growable-table,--export=malloc,--export=clap_entry
  -Wl,--export=free -Wl,-z,stack-size=1048576`; threaded adds `-pthread -Wl,--import-memory -Wl,--export-memory`.
- Threaded: imports `env.memory` (shared, 2 GiB max) and `wasi.thread-spawn` (pulled in by the shim's
  `pthread_create`), exports `clap_entry`, `malloc`, `free`, `_initialize`, `wasi_thread_start`, the
  `wclap_thread_*` shim functions and a table without a maximum.
- Single: defines and exports a non-shared memory (2 GiB max), no thread imports or shim.
- Exceptions use the standard (exnref) encoding only.

## Changes (one commit each)

1. Add `cmake/wasi-sdk-threads.cmake`: wasi-sdk 34's `wasi-sdk-pthread.cmake` still uses the removed
   `wasm32-wasi-threads` triple.
2. Skip the native `-march` flags (`cmake/compile-options.cmake`) on wasm.
3. `SIX_SINES_BUILD_GUI` (off on wasm): the JUCE editor, `clap_juce_shim`, `sst-jucegui`, `juce_dsp`, the theme
   manager and the theme/font resources are only built with it; `src/clap/six-sines-clap.cpp` guards the editor
   with `SIX_SINES_HAS_GUI`. The preset manager keeps using the header-only `sst/jucegui/data` types. `juce_dsp`
   isn't used outside `src/ui`.
4. `SIX_SINES_USE_MTS_ESP` (off on wasm): MTS-ESP needs a shared library; `synth.cpp` (register, deregister,
   `refreshMtsMaster`) and `voice.cpp` guard it with `SIX_SINES_HAS_MTS_ESP`. The editor requires it on.
5. `src/wasm/plugininfra-wasi.cpp` replaces sst-plugininfra's Linux path and platform sources (`dladdr`,
   `backtrace`, `$HOME`, which throws when unset) and drops `libdl`. User folders map to the WCLAP preopens:
   documents to `/presets/<vendor>/<product>`, shared data to `/plugin.wclap`.
6. Include `<thread>` in `six-sines-clap.cpp` (it got `std::this_thread` through the JUCE headers).
7. WCLAP build in `CMakeLists.txt`:
   - `PLUGIN_FORMATS WCLAP`, output name `six-sines`, no installer or standalone.
   - Set `ANY_WASM_TOOLCHAIN` here: clap-wrapper sets it with `PARENT_SCOPE`, which only reaches `libs/`.
   - Exceptions: the DSP uses `try`/`catch` (filesystem, preset and settings parsing), so build with exnref
     exceptions and remove clap-wrapper's PUBLIC `-fno-exceptions`. The flags go into `CMAKE_<LANG>_FLAGS` so
     configure checks use them too; otherwise sst-plugininfra's `std::filesystem` probe fails to link
     (`__cxa_throw`) and falls back to ghc::filesystem, which doesn't support WASI.
   - simde selects `_Float16` for every non-Emscripten clang target outside x86, which wasm32 doesn't have.
   - Export `free`, 1 MiB stack, 2 GiB max memory.
   - Pass a `RESOURCE_DIRECTORY`: clap-wrapper only makes the `<name>.wclap/` folder (and its `.tar.gz`) with one.
   - Override the output directory: with `ASSET_OUTPUT_DIRECTORY` clap-wrapper nests the bundle twice
     (`<name>.wclap/<name>.wclap/module.wasm`).
8. This file.
9. Link the thread-attach shim (`src/wasm/thread-shim/`) in the threaded build.
10. Add `cmake/wasi-sdk-single.cmake` for the single-threaded build.
11. Factory patches ship as files in the bundle (`factory_patches/`) instead of 11 MB of cmrc data in the module;
    on wasm the preset manager lists and reads them from `/plugin.wclap/factory_patches` (the bundle preopen),
    natively it still uses cmrc. Same set (`*.sxsnp`) and order, so factory preset indices are unchanged.
12. Compile with `-g`, keep the unstripped module as `six-sines_debug/module.wasm`, strip DWARF from the bundled
    one and repack the `.tar.gz` (clap-wrapper packs it before the strip).
13. `Patch::additionalFromState` keeps the values of a damaged state within the parameters' ranges, and takes the default for
    those that are no numbers. They stayed in the voices as NaN, also after a good state.
    Wavetables in a state are limited: at most 4096, none that claims more data than its packed bytes can hold, and
    samples that are finite and within +-100. MPE bend range and smoothing times stay within their ranges.
    The queue to the audio thread takes a whole patch or nothing, and sends the patch again when it was full. What is
    left in it on a deactivation, or when a state is loaded while inactive, no longer overrides the loaded state.
    `deactivate()` ends all notes, because the host sends no note offs for them.

## Known differences and open issues

- No GUI yet (`hasGui: false`).
- pffft has no wasm SIMD path ("building with simd disabled"); it is used for wavetable mip chains, not per sample.
- The top-level `CMAKE_POSITION_INDEPENDENT_CODE ON` makes every object `-fPIC`; not needed for a static wasm link.
