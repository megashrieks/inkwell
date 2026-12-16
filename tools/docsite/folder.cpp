// The site's folder (#395). docsite pages removes each file there that the site no longer has (a page
// renamed, an image no fence has now), so it writes only into a folder that holds its stamp, .docsite.
// A missing or empty folder gets the stamp; any other folder without it is refused before a file is
// written: docsite pages C:\Users\me\Documents --commit <sha> neither writes nor removes a file there.
// A folder that holds a junction or a symbolic link is refused too, stamped or not: the writes would
// go through it. docsite plan --site claims the folder the same way, since docshot renders the images
// into its img/ before docsite pages runs.
#include "docsite.h"

#include <windows.h>

namespace iw::docsite {

// GetFileAttributesW fails on "", so claim_folder took an empty <dir> for a missing folder: it stamped "/.docsite", the
// root of the current drive, and the cleanup listed "/*", the whole drive (#392 review 2, HIGH-1). A batch file that
// passes "%SITE%" with SITE unset gives one.
static constexpr char kEmptyFolder[] = "the folder argument is empty: name the site's folder";

bool folder_args_ok(Log& log, int argc, const char* const* argv) {
  bool empty = argc > 2 && !argv[2][0];
  for (int i = 3; i + 1 < argc; i++) {
    Str opt = cstr(argv[i]);
    empty = empty || ((opt == "--site" || opt == "--docs" || opt == "--errors") && !argv[i + 1][0]);
  }
  if (empty) report(log, "docsite", 0, "%s", kEmptyFolder);
  return !empty;
}

// The backstop of folder_args_ok: claim_folder and clean_folder refuse "" whoever calls them.
static bool folder_named(Log& log, Str dir) {
  if (!dir.len()) report(log, "docsite", 0, "%s", kEmptyFolder);
  return dir.len() != 0;
}

// A junction or a symbolic link: a reparse point whose tag is a name surrogate. Other reparse points, such as the
// files of a cloud-synced folder, are files and folders like any other, as for the library's own listing
// (fs_win32.cpp, dir_open_at).
static bool is_link(const WIN32_FIND_DATAW& data) {
  return (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && IsReparseTagNameSurrogate(data.dwReserved0);
}

// The files below root/rel, as paths relative to root. A junction or a symbolic link goes to links,
// neither entered nor listed: with build/site/img a junction to D:\shots, the cleanup would remove the
// PNGs in D:\shots that no page shows.
static bool list_below(Str root, Str rel, Array<String>* files, Array<String>* links) {
  String pattern(root);
  if (rel.len()) {
    pattern.append('/');
    pattern.append(rel);
  }
  pattern.append("/*");
  WIN32_FIND_DATAW data;
  HANDLE h;
  {
    ArenaScope scope(scratch());
    h = FindFirstFileW(utf8_to_wide(scratch(), pattern.str()), &data);
  }
  if (h == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_NOT_FOUND;
  bool ok = true;
  do {
    char name[4 * MAX_PATH];
    int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, data.cFileName, -1, name, sizeof name, nullptr, nullptr);
    if (n <= 0) {
      ok = false;
      continue;
    }
    Str leaf(name, (usize)n - 1);
    if (leaf == "." || leaf == "..") continue;
    String path(rel);
    if (rel.len()) path.append('/');
    path.append(leaf);
    if (is_link(data)) {
      if (links) links->push(move(path));
    } else if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
      ok = list_below(root, path.str(), files, links) && ok;
    } else {
      files->push(move(path));
    }
  } while (FindNextFileW(h, &data));
  ok = GetLastError() == ERROR_NO_MORE_FILES && ok;
  FindClose(h);
  return ok;
}

bool disk_list(Str dir, Array<String>* files, Array<String>* links) { return list_below(dir, Str(), files, links); }

bool disk_is_link(Str path) {
  WIN32_FIND_DATAW data;
  HANDLE h;
  {
    ArenaScope scope(scratch());
    h = FindFirstFileW(utf8_to_wide(scratch(), path), &data);
  }
  if (h == INVALID_HANDLE_VALUE) return false;
  FindClose(h);
  return is_link(data);
}

void report_link(Log& log, Str path) {
  report(log, path, 0, "a junction or a symbolic link, which docsite neither enters nor removes: remove it");
}

void report_links(Log& log, Str dir, const Array<String>& links) {
  for (const String& l : links) {
    String path(dir);
    path.append('/');
    path.append(l.str());
    report_link(log, path.str());
  }
}

// What the stamp says to whoever opens it.
static constexpr Str kStampText =
    "This folder is the documentation site that tools/docsite writes (build.bat docs). docsite pages removes\n"
    "any file here that the site does not have: keep no other file in it.\n";

static void stamp_path(Str dir, String& out) {
  out.clear();
  out.appendf("%.*s/%.*s", (int)dir.len(), dir.ptr, (int)kStamp.len(), kStamp.ptr);
}

bool claim_folder(Log& log, Str dir) {
  if (!folder_named(log, dir)) return false;
  String stamp;
  stamp_path(dir, stamp);
  PathKind kind = fs_kind(dir);
  if (kind == PathKind::File) {
    report(log, dir, 0, "a file, not a folder");
    return false;
  }
  if (kind == PathKind::Dir) {
    Array<String> files, links;
    if (!fs_list(dir, &files, &links)) {
      report(log, dir, 0, "cannot list the folder");
      return false;
    }
    bool stamped = fs_kind(stamp.str()) == PathKind::File;
    if (!stamped && (files.len || links.len)) {
      report(log, dir, 0,
             "the folder has files and no %.*s stamp, so docsite does not write the site there (it removes the files the site "
             "does not have): name a missing or empty folder, or delete this one",
             (int)kStamp.len(), kStamp.ptr);
      return false;
    }
    // A stamped site is listed too: with site/guide a junction to D:\outside, the pages would overwrite
    // D:\outside's files, and docshot (plan --site) would render into the target of a junction at img
    // (#392 review 2, HIGH-3).
    if (links.len) {
      report_links(log, dir, links);
      return false;
    }
    if (stamped) return true;
  }
  if (!fs_write(stamp.str(), kStampText)) {
    report(log, stamp.str(), 0, "cannot write the file");
    return false;
  }
  return true;
}

void write_output(Log& log, Str dir, Array<String>& outputs, Str rel, Str data) {
  String path(dir);
  path.append('/');
  path.append(rel);
  for (const String& o : outputs) {
    if (!ascii_ieq(o.str(), rel)) continue;
    report(log, path.str(), 0, "another of the site's files has this path: this one is not written");
    return;
  }
  if (!fs_write(path.str(), data)) report(log, path.str(), 0, "cannot write the file");
  outputs.push(String(rel));
}

u32 clean_folder(Log& log, Str dir, const HashMap<Str, u32>& keep) {
  if (!folder_named(log, dir)) return 0;
  String stamp;
  stamp_path(dir, stamp);
  if (fs_kind(stamp.str()) != PathKind::File) {
    report(log, dir, 0, "the folder has no %.*s stamp, so docsite removes no file there", (int)kStamp.len(), kStamp.ptr);
    return 0;
  }
  Array<String> present, links;
  u32 removed = 0;
  if (!fs_list(dir, &present, &links)) report(log, dir, 0, "cannot list the site's files");
  report_links(log, dir, links);
  for (const String& f : present) {
    if (ascii_ieq(f.str(), kStamp) || keep.find(f.str())) continue;
    String path(dir);
    path.append('/');
    path.append(f.str());
    // The disk finds a name in any case and keeps the case it has: a write to LLMS.txt rewrote llms.txt, and one to
    // notes/b.txt went into Notes. So a file the site has in another case is the site's, and takes the site's case
    // (#392 review 2, HIGH-2).
    Str site;
    keep.each([&](Str k, const u32&) {
      if (!site.len() && ascii_ieq(k, f.str())) site = k;
    });
    if (site.len()) {
      if (!fs_rename_case(dir, site))
        report(log, path.str(), 0, "cannot rename this file to %.*s, its case in the site", (int)site.len(), site.ptr);
      continue;
    }
    if (!fs_remove(dir, f.str())) {
      report(log, path.str(), 0, "cannot remove this file, which the site no longer has");
      continue;
    }
    removed++;
  }
  return removed;
}

}  // namespace iw::docsite
