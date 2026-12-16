// Linked only into x86-64-v2 executables. Compile separately at the original x86-64 baseline.
#include <cpuid.h>
#if defined(__SSE3__)
#error Compile the startup check with -march=x86-64, not the application target
#endif

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

static void check_x86_64_v2() {
  unsigned a, b, c, d;
  __cpuid(1, a, b, c, d);
  constexpr unsigned required = bit_SSE3 | bit_SSSE3 | bit_CMPXCHG16B | bit_SSE41 | bit_SSE42 | bit_POPCNT;
  if ((c & required) == required) {
    // This extended leaf also enumerates long mode, so it exists on every x86-64 CPU.
    __cpuid(0x80000001, a, b, c, d);
    if (c & bit_LAHF_LM) return;
  }
  static constexpr char message[] = "This build needs a CPU with SSE4.2 (x86-64-v2)\n";
#ifdef _WIN32
  DWORD written;
  if (!WriteFile(GetStdHandle(STD_ERROR_HANDLE), message, sizeof(message) - 1, &written, nullptr))
    MessageBoxA(nullptr, message, "Inkwell", MB_OK | MB_ICONERROR);
  ExitProcess(1);
#else
  (void)write(STDERR_FILENO, message, sizeof(message) - 1);
  _exit(1);
#endif
}

#ifdef _WIN32
// /ENTRY:iw_entry; the linker binds iw_crt_start to the target's original CRT entry point.
extern "C" int iw_crt_start();
extern "C" int iw_entry() {
  check_x86_64_v2();
  [[clang::musttail]] return iw_crt_start();
}
#else
// ELF preinit runs before ordinary DSO and executable constructors, not before ld.so or the
// IFUNC resolvers it calls during relocation. Those are system code; do not add application
// IFUNC resolvers or other v2 code that the loader could call before preinit.
__attribute__((used, section(".preinit_array"))) static void (*const iw_cpu_check)() = check_x86_64_v2;
#endif
