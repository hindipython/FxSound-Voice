/* Links the plugin to the old versions of these glibc functions, so that a package built on a new system also loads on older ones.
 * Without it a build on glibc 2.43 needs glibc 2.43. AGPL-3.0. */
#if defined(__linux__) && defined(__x86_64__) && !defined(__ASSEMBLER__)
__asm__(".symver asinf,asinf@GLIBC_2.2.5");
__asm__(".symver atan2f,atan2f@GLIBC_2.2.5");
__asm__(".symver log10f,log10f@GLIBC_2.2.5");
__asm__(".symver sqrtf,sqrtf@GLIBC_2.2.5");
__asm__(".symver fmodf,fmodf@GLIBC_2.2.5");
__asm__(".symver __isoc23_swscanf,__isoc99_swscanf@GLIBC_2.7");
__asm__(".symver __isoc23_wcstol,wcstol@GLIBC_2.2.5");
#endif
