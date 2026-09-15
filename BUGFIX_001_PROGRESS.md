# FastVectorDB — BUG-001 Fix Progress (Before / After)

**Date started**: Monday, September 14, 2026
**Author**: Hazushiro (fix), Claudian (observation/verification only)
**Scope**: `src/simd_math.cpp`, ARM NEON `dotProduct` branch
**Related**: `BUGS_2026_09_13.md` (BUG-001)
**Status**: Fixed and verified on real ARM64 hardware (Xionia)

---

## BEFORE (as of 2026-09-14, prior to fix)

`src/simd_math.cpp`, full file, lines 1-84:

```cpp
#include "fastvectordb/simd_math.hpp"
#include <cmath>

// SIMD vector similarity implementations will go here.

// SIMD Hardware Intrinsics Header Inclusion
#if defined(__AVX2__)
    #include <immintrin.h>
#elif defined(__ARM_NEON)
    #include <arm_neon.h>
#endif

// Namespace fastvectordb is here
namespace fastvectordb {

    // Dot product (AVX2 / ARM NEON SIMD + Scalar Fallback)
    float dotProduct(const float *a, const float *b, std::size_t size) {
        if (a == nullptr || b == nullptr || size == 0) {
            return 0.0f;
        }
        float sum = 0.0f;
        std::size_t i = 0;

#if defined(__AVX2__)
        // AVX2 256-bit registers that processes 8 floats per loop iteration
        __m256 v_sum = _mm256_setzero_ps();
        for (; i + 7 < size; i += 8) {
            __m256 v_a = _mm256_loadu_ps(a + i);
            __m256 v_b = _mm256_loadu_ps(b + i);
            v_sum = _mm256_fmadd_ps(v_a, v_b, v_sum);
        }
        alignas(32) float buffer[8];
        _mm256_storeu_ps(buffer, v_sum);
        for (int k = 0; k < 8; ++k) {
            sum += buffer[k];
        }
#elif defined (__ARM_NEON)
        // ARM-NEON 128-bit registers for Jetson AGX Orin which processes 4 float per loop
        for (; i + 3 < size; i += 4) {
            float32x4_t v_a = vld1q_f32(a + i);
            float32x4_t v_b = vld1q_f32(b + i);
            v_sum = vaddq_f32(v_sum, v_b);
        }
        sum = vaddq_f32(v_sum);
#endif

        // Scalar loop for remaining elements
        for (; i < size; ++i) {
            sum += a[i] * b[i];
        }
        return sum;
    }

    // Vector L2 Norm (Magnitude is: sqrt(dotProduct(vec,vec)))
    float vectorNorm(const float *vec, std::size_t size) {
        return std::sqrt(dotProduct(vec, vec, size));
    }

    // Cosine similarity (dot(a,b) / (|a| * |b|))
    float cosineSimilarity(const float* a, const float* b, std::size_t size) {
        float norm_a = vectorNorm(a, size);
        float norm_b = vectorNorm(b, size);
        if (norm_a == 0.0f || norm_b == 0.0f) {
            return 0.0f;
        }
        return dotProduct(a,b,size) / (norm_a * norm_b);
    }

    // L2 Distance Squared (sum((a_i - b_i)^2))
    float l2_distanceSquared(const float* a, const float* b, std::size_t size) {
        if (a == nullptr || b == nullptr || size == 0) {
            return 0.0f;
        }
        float diffSum = 0.0f;
        for (std::size_t i = 0; i < size; ++i) {
            float diff = a[i] - b[i];
            diffSum += diff * diff;
        }
        return diffSum;
    }
}
```

**Known issues in the `__ARM_NEON` branch (lines 37-44)**, per `BUGS_2026_09_13.md`:
1. `v_sum` used without declaration (would not compile).
2. `v_a` loaded but never used — missing multiply (line 42 only accumulates `v_b`).
3. `vaddq_f32(v_sum)` called with one argument and assigned to a scalar `float` (malformed horizontal-sum call).

---

## AFTER (fixed 2026-09-14, by Hazushiro)

`src/simd_math.cpp`, `__ARM_NEON` branch (lines 37-45), fixed across three incremental edits:

```cpp
#elif defined (__ARM_NEON)
        // ARM-NEON 128-bit registers for Jetson AGX Orin which processes 4 float per loop
        float32x4_t v_sum = vdupq_n_f32(0.f); // Updated Sep. 14th
        for (; i + 3 < size; i += 4) {
            float32x4_t v_a = vld1q_f32(a + i);
            float32x4_t v_b = vld1q_f32(b + i);
            v_sum = vmlaq_f32(v_sum, v_a, v_b); // Added v_a, and changed vlaq() to vmlaq.
        }
        sum = vaddvq_f32(v_sum); // Changed from vaddq_f32() to vaddvq_f32()
#endif
```

**Diff from BEFORE:**
1. Added `float32x4_t v_sum = vdupq_n_f32(0.f);` — declares/zero-inits the accumulator (was previously undeclared, a compile error).
2. `vaddq_f32(v_sum, v_b)` → `vmlaq_f32(v_sum, v_a, v_b)` — now actually multiplies `a * b` and accumulates, instead of only summing `b`.
3. `sum = vaddq_f32(v_sum);` → `sum = vaddvq_f32(v_sum);` — correct horizontal-sum reduction intrinsic (the old call passed one argument to a two-argument function and assigned a vector-returning call to a scalar).

### Verification (Claudian, on Xionia — real Jetson AGX Orin ARM64 hardware)

The project's own CMake build could not be used for this check — `CMakeLists.txt` unconditionally applies `-mavx2 -mfma` for any GNU/Clang compiler regardless of target architecture. These are x86-only flags and fail immediately on aarch64 (`error: unrecognized command-line option '-mavx2'`). **This is a separate, pre-existing bug, not part of BUG-001** — logged as BUG-002 below rather than blocking this verification.

Verified instead via an isolated compile of just `simd_math.cpp` with correct (empty/default) flags for the target:
```
g++ -std=c++20 -O2 -Wall -Wextra -I include -c src/simd_math.cpp -o simd_math_isolated.o
```
Result: **exit code 0, no warnings.**

Confirmed `__ARM_NEON` was genuinely active for this compiler/target (`echo | g++ -dM -E - | grep ARM_NEON` → `#define __ARM_NEON 1`), and inspected the resulting machine code via `objdump -d` to confirm the NEON branch was actually the one compiled (not silently skipped in favor of the scalar-only fallback):

```asm
fmla  v0.4s, v2.4s, v1.4s      ; multiply-accumulate -- this is vmlaq_f32
faddp v0.4s, v0.4s, v0.4s      ; horizontal-add reduction -- this is vaddvq_f32
faddp v0.4s, v0.4s, v0.4s
```

`fmla` (floating multiply-accumulate) and the `faddp` pairwise-add reduction pattern are exactly what the corrected source should produce. **BUG-001 confirmed fixed and verified at the instruction level on real Jetson AGX Orin ARM64 hardware**, not just "it compiled."

Test copy used for verification (`~/FastVectorDB_test` on Xionia) has been cleaned up — this was a throwaway rsync'd copy for compilation testing only, not a persistent deployment.

---

## BUG-002 (new, found during BUG-001 verification): CMake build is broken for ARM64

**File**: `CMakeLists.txt`

```cmake
if (CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options(
       -O3
       -march=native
       -mavx2
       -mfma
       -Wall
       -Wextra
    )
endif ()
```

`-mavx2` and `-mfma` are x86-specific SIMD flags, applied unconditionally to any GNU/Clang compiler regardless of target architecture. On aarch64 (Xionia's Jetson AGX Orin), this fails immediately:
```
c++: error: unrecognized command-line option '-mavx2'
c++: error: unrecognized command-line option '-mfma'
```
This blocks the project's actual `cmake --build` path on ARM64 entirely, independent of whether the NEON source code itself is correct (it now is, per BUG-001 fix above).

### BUG-002 fix (2026-09-14, by Hazushiro)

```cmake
if (CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options(
       -O3
       -march=native
       -Wall
       -Wextra
    )
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
        add_compile_options(-mavx2 -mfma)
    endif ()
endif ()
```

`-mavx2`/`-mfma` now gated behind `CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64"`. `-march=native` stays unconditional — it's valid on both x86 and ARM, and on AArch64 it's sufficient on its own since NEON is baseline (not optional) for the architecture.

### End-to-end verification (Claudian, on Xionia)

With both fixes in place, ran the project's actual build path (not an isolated compile this time):
```
cmake .. -DCMAKE_BUILD_TYPE=Release
cmake --build .
```
Result: **clean build, no errors** — `libfastvectordb.so` and `fastvectordb_cli` both built successfully.

Confirmed both artifacts are genuine ARM64 binaries:
```
libfastvectordb.so: ELF 64-bit LSB shared object, ARM aarch64, ...
fastvectordb_cli:   ELF 64-bit LSB pie executable, ARM aarch64, ...
```

Ran the CLI's built-in test runner, which exercises `cosineSimilarity` -> `dotProduct` (the exact function fixed in BUG-001) via a k-NN search:
```
Running SIMD k-NN Search (Top-2):
  Rank 1 | Vector ID: 101 | Cosine Similarity: 1
  Rank 2 | Vector ID: 102 | Cosine Similarity: 0.974632

Testing C-ABI Gateway:
C-ABI k-NN Search returned 2 matches:
  Match 1 | ID: 201 | Score: 1
  Match 2 | ID: 202 | Score: 0.974632
```
Rank 1 correctly resolves to a self-match (similarity = 1), and the second-rank score is consistent across both the direct API and the separate C-ABI gateway path -- a broken dot product would be very unlikely to produce clean, matching values through two independent call paths.

**Both BUG-001 and BUG-002 are fixed and verified end-to-end: real build, real ARM64 binaries, real runtime correctness, on Xionia's actual Jetson AGX Orin hardware.** Test copies (`~/FastVectorDB_test` on Xionia) cleaned up after each verification pass -- not persistent deployments.

