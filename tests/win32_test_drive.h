#pragma once
#include <windows.h>

namespace iw::test {
// The drive mapping journal and its Global\ mutex follow the local DOS device namespace.
inline bool fixture_drive_value(wchar_t (&value)[64], const TOKEN_STATISTICS& stats) {
  return swprintf(value, IW_COUNT(value), L"InkwellTestDrive-%08lx-%08lx",
                  (DWORD)stats.AuthenticationId.HighPart, stats.AuthenticationId.LowPart) > 0;
}

inline bool fixture_drive_mutex_name(wchar_t (&name)[80], const TOKEN_STATISTICS& stats) {
  wchar_t value[64];
  return fixture_drive_value(value, stats) && swprintf(name, IW_COUNT(name), L"Global\\%ls", value) > 0;
}

inline bool fixture_token_stats(TOKEN_STATISTICS& stats) {
  HANDLE token;
  if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
  DWORD bytes;
  BOOL ok = GetTokenInformation(token, TokenStatistics, &stats, sizeof stats, &bytes);
  CloseHandle(token);
  return ok != FALSE;
}

inline bool fixture_owner_value(wchar_t (&value)[64], const wchar_t* mutex_name, DWORD session) {
  if (!wcsncmp(mutex_name, L"Global\\", 7))
    return swprintf(value, IW_COUNT(value), L"%ls-owner", mutex_name + 7) > 0;
  return !wcsncmp(mutex_name, L"Local\\", 6) &&
         swprintf(value, IW_COUNT(value), L"InkwellTest%ls-%lu", mutex_name + 6, session) > 0;
}

struct FixtureJournal {
  HKEY key = nullptr;
  wchar_t value[64]{};
  explicit FixtureJournal(const wchar_t* mutex_name = nullptr) {
    if (mutex_name) {
      DWORD session;
      if (!ProcessIdToSessionId(GetCurrentProcessId(), &session) ||
          !fixture_owner_value(value, mutex_name, session)) return;
    } else {
      TOKEN_STATISTICS stats;
      if (!fixture_token_stats(stats) || !fixture_drive_value(value, stats)) return;
    }
    RegCreateKeyExW(HKEY_CURRENT_USER, L"Volatile Environment", 0, nullptr, REG_OPTION_VOLATILE,
                    KEY_QUERY_VALUE | KEY_SET_VALUE, nullptr, &key, nullptr);
  }
  ~FixtureJournal() { if (key) RegCloseKey(key); }
};

template <typename Remove>
inline bool remove_journal_target(const wchar_t* mappings, const wchar_t* target, Remove remove) {
  for (const wchar_t* p = mappings; *p; p += wcslen(p) + 1)
    if (!_wcsicmp(p, target)) return remove(p);
  return true;
}

inline bool recover_drive() {
  FixtureJournal j;
  if (!j.key) return false;
  wchar_t entry[32768];
  DWORD bytes = sizeof entry, type;
  LONG r = RegQueryValueExW(j.key, j.value, nullptr, &type, (BYTE*)entry, &bytes);
  if (r == ERROR_FILE_NOT_FOUND) return true;
  if (r != ERROR_SUCCESS || type != REG_SZ || bytes < 9 * sizeof(wchar_t) || bytes % sizeof(wchar_t) ||
      entry[bytes / sizeof(wchar_t) - 1] || entry[0] < L'D' || entry[0] > L'Z' || entry[1] != L':' ||
      wcsncmp(entry + 2, L"\\??\\", 4)) return false;
  wchar_t device[] = {entry[0], L':', 0}, actual[32768];
  if (QueryDosDeviceW(device, actual, IW_COUNT(actual))) {
    if (!remove_journal_target(actual, entry + 2, [&](const wchar_t* p) {
          return DefineDosDeviceW(DDD_RAW_TARGET_PATH | DDD_REMOVE_DEFINITION | DDD_EXACT_MATCH_ON_REMOVE, device, p);
        })) return false;
  } else if (GetLastError() != ERROR_FILE_NOT_FOUND) return false;
  return RegDeleteValueW(j.key, j.value) == ERROR_SUCCESS;
}

inline wchar_t claim_drive(const wchar_t* path) {
  FixtureJournal j;
  auto error = [](const char* what, DWORD code) -> wchar_t {
    fail(__FILE__, __LINE__, "%s (error %lu)", what, code);
    return 0;
  };
  if (!j.key) return error("opening drive journal", GetLastError());
  wchar_t entry[32768], existing[32768];
  if (wcsncmp(path, L"\\\\?\\", 4)) return error("expected a verbatim drive target", ERROR_BAD_PATHNAME);
  for (wchar_t letter = L'Z'; letter >= L'D'; --letter) {
    wchar_t device[] = {letter, L':', 0};
    if (QueryDosDeviceW(device, existing, IW_COUNT(existing)) || GetLastError() == ERROR_INSUFFICIENT_BUFFER) continue;
    DWORD why = GetLastError();
    if (why != ERROR_FILE_NOT_FOUND) return error("querying drive letter", why);
    int n = swprintf(entry, IW_COUNT(entry), L"%ls\\??\\%ls", device, path + 4);
    if (n < 0) return error("drive journal target too long", ERROR_BUFFER_OVERFLOW);
    LONG r = RegSetValueExW(j.key, j.value, 0, REG_SZ, (const BYTE*)entry, (DWORD)((n + 1) * sizeof(wchar_t)));
    if (r != ERROR_SUCCESS) return error("writing drive journal", r);
    if (DefineDosDeviceW(DDD_RAW_TARGET_PATH, device, entry + 2)) return letter;
    why = GetLastError();
    r = RegDeleteValueW(j.key, j.value);
    if (r != ERROR_SUCCESS) return error("clearing drive journal after failed claim", r);
    if (why == ERROR_ALREADY_EXISTS || why == ERROR_FILE_EXISTS || why == ERROR_ALREADY_ASSIGNED ||
        QueryDosDeviceW(device, existing, IW_COUNT(existing))) continue;
    return error("defining drive letter", why);
  }
  skip("no free drive letter from D: to Z:");
  return 0;
}
}
