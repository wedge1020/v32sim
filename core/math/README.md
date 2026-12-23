Float functions the CPU and the GPU need, so that every build of the core gives the same last bit
whatever C library it is linked with. Unchanged but for two BSD #include lines taken out of fdlibm, and the nearest floats for pi in atan2f
(`pi`, `pi_lo`) and the limit 2^25 in atanf, both as in glibc; the results are those of glibc 2.39.

- sinf*, cosf*, logf*, powf*, exp2f_data, math_config.h, math_errf (LICENSE-optimized-routines): sinf, cosf, logf, powf from Arm's optimized-routines v24.05
  (github.com/ARM-software/optimized-routines, `math/`), MIT or Apache-2.0 with LLVM exception.
- fdlibm: acosf, atan2f, atanf in the NetBSD copy (`lib/libm/src/`) of Sun's fdlibm; license in each file.
  `math_private.h` is ours: the few macros they need.
