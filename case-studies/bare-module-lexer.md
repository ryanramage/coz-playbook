# bare-module-lexer: CommonJS/ESM import and export lexer

**Result:** +12.8% (206 → 233 MB/s) with byte-identical output. Draft PR [holepunchto/bare-module-lexer#51](https://github.com/holepunchto/bare-module-lexer/pull/51); CI passes.

**Regime:** throughput, single-threaded, CPU-bound.

## Benchmark

`bench/lex.c` lexes 6,162 real `.js`/`.cjs`/`.mjs` files (38.5 MB) taken from keet's `node_modules`, loaded into memory up front.
- **Progress points:** one per 64 KiB lexed, because file sizes vary enormously.
- **`--digest`:** hashes every import, export, name and attribute range.

## Calibration

A near-exact match, which is why this module was a good test of coz:

| Planted line speedup | 25% | 50% | 75% | 100% |
|---|---|---|---|---|
| coz predicted | 12.7% | 25.5% | 35.7% | 49.5% |
| measured | 12.7% | 25.1% | 37.2% | 49.4% |

## Finding

The lexer is `static inline` in `lib/lex.h`.
- **First profile:** 99% of samples landed on the benchmark's call line, because coz charges inlined code to the outermost in-scope call site.
- **After scoping to the header** (`-s '%/lib/lex.h'`): the identifier scan loop plus its inlined `is_id_start()` took about 28% of samples. Each byte went through a chain of six or seven range comparisons.

## Fix

A 256-entry byte-class table, with the predicates rewritten as table lookups. Their names and signatures didn't change.

## Verification

- **Predicates:** identical to the old ones for all 256 bytes (checked exhaustively).
- **Output:** the corpus digest is unchanged (`d8c3a0b73b3de671`).
- **Tests:** 333/333 under Bare and Node.
- **Lint and format:** lint is clean. The table is wrapped in `// clang-format off/on`, so clang-format reports no new warnings.

## Lessons

- **Scope to the header for inlined code.**
- **Build the benchmark outside the repo.** CMake's Makefile generator writes `compiler_depend.ts` files, and lint picked them up.
- **After the fix the profile is flat.** The remaining costs are the dispatch loop, `skip_trivia` and a linear keyword search, each small.
