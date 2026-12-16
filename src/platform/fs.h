#pragma once
// File system layer: folder listings streamed in batches, change notifications, file operations
// (create, rename, copy, move, trash, restore, delete), volumes and places, file types, and the
// natural name order of file managers.
//
// Everything that touches the disk runs on worker threads; results reach the UI thread through
// platform::post(), so callbacks run on the thread that runs the platform loop (run() or pump()),
// never inside the call that started the work. Workers start on first use and sleep in the OS
// when idle (no polling), watchers wait in the OS for change notifications.
//
// Paths are UTF-8, absolute. Windows accepts / and \ and paths beyond MAX_PATH (they become \\?\
// paths inside); names the OS stores as unpaired UTF-16 surrogates come back as WTF-8, so every
// listed name opens again. Linux names are bytes: they come back as stored, valid UTF-8 or not.
//
//   struct Folder {
//     fs::Listing* listing = nullptr;
//     Array<const fs::Entry*> rows;
//   };
//   void open(Folder* f, Str path) {
//     if (f->listing) fs::list_close(f->listing);  // a new navigation cancels the old listing
//     f->rows.clear();
//     f->listing = fs::list({.path = path,
//                            .watch = true,
//                            .on_batch = [f](fs::Listing* l, Slice<const fs::Entry>) {
//                              Slice<const fs::Entry* const> s = fs::list_sorted(l);  // sorted on the worker
//                              f->rows.clear();
//                              f->rows.append(s.data, (u32)s.len);
//                            },
//                            .on_change = [f](fs::Listing*, Slice<const fs::Change> changes) { apply(f, changes); },
//                            .sorted = true,
//                            .order = {.by = fs::SortBy::Name}});
//   }
#include "platform/platform.h"

namespace iw::fs {

// Why something failed.
enum class Error : u8 {
  None,
  NotFound,      // the path, or a folder on the way to it, does not exist
  AccessDenied,  // permissions, or a protected system file
  Exists,        // the target exists (rename, create folder, a file where a folder is copied)
  NotEmpty,      // a folder to remove still has entries
  NotDir,        // a path that should be a folder is a file
  Busy,          // in use by another process (Windows sharing violations), changed while a move copied it, or not as OpOptions::expect says
  // Windows: a folder could not be renamed, moved or removed although it may be, because something
  // below it is open (another program's file or folder, or ours past a bounded wait: OpResult::held)
  OpenBelow,
  NoSpace,       // the volume is full, or a quota is
  ReadOnly,      // the volume is read-only
  InvalidName,   // a name the file system rejects, or a path too long for it
  Invalid,       // makes no sense: a folder copied into itself, a root deleted, a path with "..", a link for a folder
  Unsupported,   // not possible here: no trash on this volume, no links on this file system, a pipe or device to copy
  Cancelled,     // op_cancel stopped the operation
  Io,            // a device or network error, or anything else
};
// "not found", "access denied"... (English, lower case).
Str error_text(Error e);

// ---------------------------------------------------------------------------------------------
// Entries

enum EntryFlag : u32 {
  EntryDir = 1 << 0,       // a folder (a link to one has EntryLink or EntryJunction too)
  EntryHidden = 1 << 1,    // Windows: the hidden attribute. POSIX: a name starting with '.', macOS also UF_HIDDEN
  EntrySystem = 1 << 2,    // Windows: the system attribute
  EntryReadonly = 1 << 3,  // Windows: the read-only attribute. POSIX: no write permission bit; macOS also locked
  EntryLink = 1 << 4,      // a symbolic link (Windows: a symlink reparse point). Size and times are the link's
  EntryJunction = 1 << 5,  // Windows: a mount point (junction) to a folder
  EntryReparse = 1 << 6,   // Windows: any reparse point (links, junctions, cloud files, deduplicated files)
  EntryOffline = 1 << 7,   // the data is not on this machine: a cloud placeholder (opening it downloads it)
  EntrySpecial = 1 << 8,   // POSIX: a device, a pipe or a socket
  EntryExec = 1 << 9,      // POSIX: an executable file (any execute permission bit)
  EntryCopiedTree = 1 << 10,  // OpPlaced::entry only: size is the copied folder's descendant fingerprint
  EntryLocalReparse = 1 << 11,  // Windows: known local file data (dedup), no name redirection or recall
};

// A file or folder as its parent folder lists it. 56 bytes; the name lives with the entry (in the
// listing's memory), so entries are never allocated one by one.
struct Entry {
  const char* name_ptr = nullptr;  // UTF-8 (see above), null-terminated
  u32 name_len = 0;
  u32 flags = 0;      // EntryFlag bits
  u64 size = 0;       // bytes (0 for folders)
  i64 modified = 0;   // nanoseconds since 1970-01-01 UTC; 0: unknown
  i64 created = 0;    // 0 where the file system does not keep it (older Linux file systems)
  i64 accessed = 0;   // many systems update it lazily or never
  u64 id = 0;         // the file id within its volume (NTFS file reference, inode); 0: unknown

  Str name() const { return {name_ptr, name_len}; }
  bool is_dir() const { return flags & EntryDir; }
};

// ---------------------------------------------------------------------------------------------
// Change notifications

enum class ChangeKind : u8 {
  Added,     // entry: the new entry
  Removed,   // entry: only the name is set
  Modified,  // entry: the new size, times and flags
  Renamed,   // entry: the entry under its new name; old_name: the name it had (macOS: Removed, Added)
  Rescan,    // notifications were lost (the OS buffer overflowed): list the folder again
  Gone,      // the folder cannot be watched (any more): deleted, moved, its volume gone; nothing follows
  Limited,   // recursive (Linux): folders below past the watch limits go unwatched, their changes unseen
  // Windows: an operation renamed or moved the folder (or one above it), and the watch follows it:
  // entry.name() is its new full path. List the folder again there (changes after it are there).
  Moved,
};

// One change of a watched folder. Apply changes in order, as upserts: Added and Modified insert
// the entry or update it, Removed removes the name if present (it may not be), Renamed removes
// old_name and upserts entry. Changes of one delivery are coalesced: a burst of writes to a file
// arrives as one Modified, a file created and deleted again as one Removed.
struct Change {
  ChangeKind kind = ChangeKind::Added;
  Entry entry;
  Str old_name;
};

struct Watch;

struct WatchOptions {
  Str path;
  // The folders below it too, at any depth: change names are then paths relative to the folder
  // ("sub\b.txt" on Windows, "sub/b.txt" elsewhere). A folder moved in arrives as itself (list it
  // for its contents; Linux may report its entries as Added too), one moved out as itself only
  // (what was below it went with it). A move from one folder of the tree to another is Renamed on
  // Linux, Removed and Added on Windows and macOS. Windows: one subtree ReadDirectoryChangesExW;
  // macOS: FSEvents watches the tree anyway; Linux: an inotify watch per folder, added as folders
  // appear, at most kWatchFolders per watch (and the system's fs.inotify.max_user_watches): past
  // them, Limited.
  bool recursive = false;
  // Changes in order, on the UI thread, valid during the call only (copy what you keep).
  Fn<void(Watch*, Slice<const Change>)> on_change;
};

// Watches the entries of a folder (with recursive, its whole tree): Windows ReadDirectoryChangesExW,
// Linux inotify, macOS FSEvents. A folder that cannot be watched delivers Gone.
constexpr u32 kWatchFolders = 16384;
Watch* watch(const WatchOptions& o);
// Stops watching: no callbacks after this returns. Frees w once its worker lets go of it. Windows:
// the folder stays open a moment longer, and a folder cannot be renamed or removed while something
// below it is open: operations started after unwatch (op_start) wait for it to close. Watches that
// still run are paused instead (see OpResult::held).
void unwatch(Watch* w);

// ---------------------------------------------------------------------------------------------
// Listing

struct Listing;

// Directory opened by an enumeration, not an entry inside it. IDs are volume-local and may be
// reused by the filesystem after deletion. An unavailable identity is never an object key.
struct DirectoryIdentity {
  u64 volume = 0, object_low = 0, object_high = 0;
  bool available() const { return volume && (object_low || object_high); }
  bool operator==(const DirectoryIdentity&) const = default;
};

// An order of entries (sort, sorted listings).
enum class SortBy : u8 { Name, Size, Modified, Created, Type };
struct SortOptions {
  SortBy by = SortBy::Name;
  bool descending = false;
  bool folders_first = true;  // folders before files whatever the direction
};

struct ListResult {
  Error error = Error::None;  // why the listing stopped early (entries delivered so far stand)
  u32 os_error = 0;           // the OS code behind error (GetLastError, errno)
  u32 count = 0;              // entries delivered
};

struct ListOptions {
  Str path;
  // Sizes and times. Windows and macOS get them with the names at no cost; Linux pays a statx per
  // entry. false: names and kinds only (sizes and times 0), for trees of folders and counts.
  bool details = true;
  // Watches the folder too: the watch starts before the listing, so nothing that changes while it
  // runs is missed, and its changes (on_change) come after on_done, never between batches: those
  // kept meanwhile right after on_done returns, in the same task.
  bool watch = false;
  // Query this listing's existing directory handle on the worker, once. Off by default.
  bool directory_identity = false;
  // Later batches come at most this often (the first one as soon as the OS hands over entries),
  // so a UI that sorts every batch sorts a few times, not once per OS call.
  u32 interval_ms = 16;
  // Entries in the order the OS lists them, on the UI thread. They stay valid until list_close.
  Fn<void(Listing*, Slice<const Entry>)> on_batch;
  // After the last batch: done, or failed (result.error). Not called once list_close was called.
  Fn<void(Listing*, const ListResult&)> on_done;
  // With watch: the folder's changes after on_done (see Change), valid during the call only.
  Fn<void(Listing*, Slice<const Change>)> on_change;
  // Keeps the entries sorted on the worker as they come (each batch sorted, then merged in), so
  // the UI thread never sorts a big folder: list_sorted gives every delivered entry in this order,
  // updated before each on_batch.
  bool sorted = false;
  SortOptions order;
};

// Lists a folder on a worker thread: on_batch gets the entries in batches (the first one fast, so
// the UI shows content at once), then on_done runs. Windows: GetFileInformationByHandleEx
// directory queries on one handle with a growing buffer; Linux: getdents64 and statx; macOS:
// getattrlistbulk.
Listing* list(const ListOptions& o);
// Cancels the listing (and its watch): no callbacks after this returns, even for batches already
// on their way. The entries are freed once the worker lets go of them: drop every pointer first.
void list_close(Listing* l);
// Every entry delivered so far, contiguous (each batch is the next range of it).
Slice<const Entry> list_entries(const Listing* l);
// On the delivery thread: available starting with the first on_batch (on_done for an empty
// directory). Unavailable before delivery, on failed completion, if not requested, or if the
// backend has no usable IDs.
//   auto id = fs::list_directory_identity(listing);  // use the exact path instead if !id.available()
DirectoryIdentity list_directory_identity(const Listing* l);
// Bytes the listing holds for its entries and names (memory per entry benchmarks).
usize list_memory(const Listing* l);
// With ListOptions::sorted: every entry delivered so far, in the listing's order. Valid until the
// listing's next callback (the next one may bring a new array).
Slice<const Entry* const> list_sorted(const Listing* l);
// Sorts items on a worker (copied first: the app may change its array at once), then done gets
// them sorted, on the UI thread, valid during the call. For a new order of a big folder:
//
//   fs::list_sort(f->listing, f->rows.slice(), {.by = fs::SortBy::Size},
//                 [f](fs::Listing*, Slice<const fs::Entry*> s) { f->rows.clear(); f->rows.append(s.data, (u32)s.len); });
//
// A newer list_sort of the listing supersedes this one (its done never runs); list_close cancels
// it. The entries must stay valid until done: the listing's own do (list_close keeps them until
// the sort lets go), others (copies of changes) the app keeps until done, or after list_close
// until idle().
void list_sort(Listing* l, Slice<const Entry* const> items, const SortOptions& o,
               Fn<void(Listing*, Slice<const Entry*>)> done);

// ---------------------------------------------------------------------------------------------
// Operations

enum class OpKind : u8 {
  CreateFolder,  // target: the folder to create (with Resolution::KeepBoth, "name (2)" if taken)
  Rename,        // sources[0]: the item; target: its new name (a name, not a path)
  Copy,          // sources into the folder target (trees included; links are copied as links; pipes, sockets and devices fail with Unsupported)
  // sources into the folder target: renames on one volume. Across volumes each source is copied
  // whole first, then what was copied is deleted, if still as it was: what came into the source
  // meanwhile stays (with its folders), and so does a file that changed after its copy (Busy).
  Move,
  // sources to the recycle bin or trash; OpResult::trashed says where each went. An item the trash
  // cannot take (a volume without one; Windows: too big for it) fails with Unsupported and stays:
  // never deleted for good without asking (the app can offer Delete).
  Trash,
  Restore,       // sources (trashed locations from OpResult::trashed) back to targets (original paths)
  // sources, permanently: folders with everything inside, links and junctions themselves, never what
  // they point to (the walk does not follow a link swapped in for a folder while it runs: Invalid).
  Delete,
};

// What to do when a target already exists.
enum class Resolution : u8 {
  Ask,       // call on_conflict and wait for op_resolve (no on_conflict: Skip)
  Skip,      // leave the existing item, skip this one
  // Replace the existing item, once the new one is whole: a copy goes to a temporary name next to it
  // and takes its place in one rename, so a failure or a cancel leaves it as it was. A link there is
  // replaced, never written through. A folder onto a folder merges (its entries meet one by one);
  // otherwise folders neither replace nor get replaced (Exists). The same file under another path
  // (through a link to a folder, a hard link) is no conflict: a copy goes next to it, a move is done.
  Replace,
  KeepBoth,  // give the new item a free name: "name (2).ext"
  Cancel,    // stop the operation: on_done follows with cancelled set
};

struct OpProgress {
  u64 bytes_done = 0, bytes_total = 0;  // file bytes; the totals grow while sources are scanned
  u32 items_done = 0, items_total = 0;  // files, folders and links
  bool scanning = false;                // still counting the sources (totals not final)
  Str current;                          // the source path being worked on
};

struct OpConflict {
  Str source;   // the item being copied, moved or created
  Str target;   // the existing item in the way
  Entry source_entry, target_entry;  // their sizes and times, to show the choice
  bool changed_copy = false;  // Trash undo: ask whether this changed copied folder may go to trash
};

// One pending move-undo leaf (a file, link, or empty directory). folders holds the original
// directory IDs from root down to its parent, empty for root itself. No link is traversed.
struct OpRemaining {
  Str root, source;
  Entry entry;  // nameless; nonzero file ID
  Slice<const u64> folders;
};

// An item an operation placed whole (OpResult::placed).
struct OpPlaced {
  Str source;  // Copy, Move, Rename: the source path (CreateFolder: empty)
  Str path;    // where the item is now (KeepBoth may have renamed it)
  // The item there once placed (no name; the file id filled in; a folder's size: the entries directly
  // in it): OpOptions::expect takes it to touch the item again only while it is still the same (an
  // undo). For a newly copied folder, EntryCopiedTree marks size as a fingerprint of descendants'
  // relative names, kinds and file sizes and modification times, taken from the copy walk.
  Entry entry;
  bool existing = false;  // merged into or replaced an item that was there (Resolution::Replace)
  Slice<const OpRemaining> leaves;  // record_move: initial undo journal; empty if not provable
};

struct OpChildPlacement {
  Str source, actual_destination;
};

struct OpPartialMove {
  // The source root remains. Only these maximal source
  // subtrees were removed by cleanup; an empty list means no source removal was confirmed.
  Slice<const Str> retired_roots;
};

struct OpTransfer {
  Str source, actual_destination;
  u32 flags = 0;  // EntryFlag bits of the source as placed
  bool merged_dir = false;  // an existing directory; transferred children have their own records
  u32 sequence = 0;         // strictly increasing within this operation
  const OpPartialMove* partial_move = nullptr;  // copy/delete fallback only; valid through on_done
  Slice<const Str> link_roots;  // links inside a copied subtree: the link itself was placed, nothing below it was
  bool incomplete_dir = false;  // newly created directory only; surviving children have separate receipts
};

struct OpResult {
  Error error = Error::None;  // the first failure (None: everything done, or skipped by choice)
  u32 os_error = 0;
  Str error_path;             // where it failed
  bool cancelled = false;
  // Moving onto a distinct hard link counts as skipped: both names stay.
  // A move onto the same directory entry through an alias still counts as done.
  u32 done = 0, skipped = 0, failed = 0;  // items: files, folders and links
  // CreateFolder and Rename: the path of the new item. Copy and Move: the path the last top-level
  // source got (KeepBoth may have renamed it). Restore: the last successful destination.
  Str path;
  // Trash: where each source went (parallel to sources; empty when unknown or not trashed).
  Slice<const Str> trashed;
  // Copy, Move, Rename and CreateFolder: each top-level item placed whole, in source order. An item
  // skipped, failed or cancelled midway is not here (nor is its path: a guess could name another).
  Slice<const OpPlaced> placed;
  // Copy/Move: nested entries placed whole under a different name during a merge, even when a
  // sibling was skipped. For example, KeepBoth can place "src/set/note" at "dst/set/note (3)".
  // Ordinary children and top-level placements are not repeated. Paths live through on_done.
  Slice<const OpChildPlacement> renamed_children;
  // With record_transfers: confirmed Copy/Move/Restore placements, in sequence order. A whole
  // new subtree gets one record. Merges and interrupted new directories report the children
  // actually placed; a failed or skipped sibling does not suppress them. Paths live through on_done.
  Slice<const OpTransfer> transfers;
  // Move, Restore and operations guarded by expect: whole sources completed, in input order.
  // Unlike placed, success does not depend on reading destination metadata or a trash location.
  // An unguarded move stores one Str view per wholly moved input, reusing its owned path bytes.
  Slice<const Str> completed_sources;
  // Guarded move: original leaves not yet undone, grouped by source root. An emptied folder
  // still awaiting removal is a leaf. Never substitute freshly observed IDs on retry.
  Slice<const OpRemaining> remaining;
  // Windows: Rename, Move, Trash and Delete first pause this process's watches of a source folder
  // or a folder below it (on local drives matched by file identity, so through junctions and subst
  // drives too), and wait up to 2 s for its listings still reading there to end. After the
  // operation, before on_done, the watches go on: Moved (their folder's new path) or Rescan, Gone
  // where their folder went away; a listing waited for has its on_done first, then its watch's
  // Moved. held: the path of a watch or listing of ours still open there when that wait ran out
  // (empty: none); with OpenBelow it is the likely cause. Valid through on_done. A tab of a file
  // manager still reading "\\srv\d\Drafts\Art" (a slow share) while "\\srv\d\Drafts" is renamed:
  //
  //   if (r.error == fs::Error::OpenBelow && r.held.len())  // "\\srv\d\Drafts\Art"
  //     status("Cannot rename Drafts: Drafts\\Art is open in another tab");
  //   else if (r.error == fs::Error::OpenBelow)               // another program's handle
  //     status("Cannot rename Drafts: a file or folder in it is open in another program");
  Str held;
};

struct Op;

struct OpOptions {
  OpKind kind = OpKind::Copy;
  Slice<const Str> sources;  // copied: they may go away once op_start returns
  Str target;
  // Restore: the original path of each source. Move: each source's own destination path (folder
  // and name; target unused), parallel to sources.
  Slice<const Str> targets;
  // Move, Rename and Trash: each source as it was when placed (OpPlaced::entry), parallel to sources.
  // A source that is another item now, or changed (kind, file id, size, modified time; a folder:
  // entries come or go directly in it) is left alone. A copied tree also checks descendants;
  // Trash asks on_conflict before trashing a changed copy (only an explicit Replace permits it).
  // Other expectation mismatches fail with Busy.
  Slice<const Entry> expect;
  bool record_move = false;  // capture IDs of newly placed move trees for undo (opt in)
  bool record_transfers = false;  // observe exact placements, e.g. for path-keyed metadata; no records or path copies by default
  // Rename: the target is a name the source had before (an undo), so the Windows rules for a
  // trailing dot or space and for device names do not apply. A separator, an empty name, "."
  // and ".." are still refused.
  bool restore_name = false;
  // Guarded Move: the complete saved journal for the supplied roots, copied on start. Directory
  // IDs and exact pending names (including each root's own spelling, not listing order) authorize
  // retry, not pre-move folder counts or timestamps.
  // A missing root or unknown leaf/ancestor ID in a supplied journal is invalid.
  Slice<const OpRemaining> pending;
  Resolution conflicts = Resolution::Ask;
  // On the UI thread, throttled to interval_ms between scan completion, interactive conflicts
  // and completion. Progress is published before on_conflict. Valid during the call.
  Fn<void(Op*, const OpProgress&)> on_progress;
  // A target exists and conflicts is Ask: answer with op_resolve, now or later (the worker waits).
  // The conflict is valid during the call only. Copy, Move and Rename (with or without expect)
  // recheck the source after the answer, and the target before replacing or merging it. If an
  // unguarded target changes after it was shown, on_conflict is called again (at most three
  // dialogs per item, resetting Replace all to Ask); Replace fails with Busy only when the source
  // or target changed after it was shown (or a guarded identity cannot be read), or after the third
  // dialog. Restore also checks the presented pair; guarded merges check enclosing folders before
  // continuing.
  Fn<void(Op*, const OpConflict&)> on_conflict;
  // Always called once, last (after a cancel too); the Op is freed when it returns.
  Fn<void(Op*, const OpResult&)> on_done;
  u32 interval_ms = 50;
};

// Starts an operation on a worker thread. Multi-item operations go on after an item fails (the
// result counts failures and keeps the first error); a move deletes a source only once all of it
// was copied. Paths must be absolute, without "." or ".." components (Windows: on a drive or a
// share): others fail with Invalid before anything is touched.
Op* op_start(const OpOptions& o);
// Start observing subsequent placements for a pending operation, e.g. when a user first
// tags its source at a conflict prompt. Does not replay earlier placements: a copy walk
// already in progress reports its newly observed children, not an unverified whole subtree.
void op_record_transfers(Op* op);
// Stops the operation between items or within a file copy (the partial file is removed; a file it
// was to replace stays as it was). on_done follows with cancelled set.
void op_cancel(Op* op);
// Answers the pending conflict. all: the same answer for the rest of this operation's conflicts.
void op_resolve(Op* op, Resolution r, bool all = false);

// ---------------------------------------------------------------------------------------------
// Volumes and places

enum class VolumeKind : u8 { Fixed, Removable, Network, Optical, Ram, Virtual, Unknown };

enum VolumeFlag : u8 {
  VolumeReadonly = 1,
  VolumeSystem = 2,  // holds the OS (C:\, /)
  VolumeReady = 4,   // mounted with media: label, file system and space are known
};

struct Volume {
  Str path;    // where its root is: "C:\", "/", "/media/usb", "/Volumes/Backup"
  Str label;   // its name ("Macintosh HD"); may be empty
  Str fs;      // file system: "NTFS", "ext4", "apfs"
  Str device;  // "/dev/sda1", "\\server\share"; empty when unknown
  u64 total = 0, free = 0, available = 0;  // bytes; available: free for this user (quotas applied)
  VolumeKind kind = VolumeKind::Unknown;
  u8 flags = 0;  // VolumeFlag bits
};

// The volumes a file manager shows (drive letters; mounted disks, removable media and network
// shares, not pseudo file systems), on a worker (an absent network share can take seconds to
// answer), then done on the UI thread. The volumes are valid during the call.
void volumes(Fn<void(Slice<const Volume>)> done);
// The same, synchronously, allocated from a.
Slice<const Volume> query_volumes(Arena& a);

// Tells the app when volumes come or go (a disk mounted or unmounted, media inserted or ejected,
// a drive letter or network drive mapped), so a sidebar can call volumes() again:
//
//   VolumeWatch* vw = watch_volumes([] { volumes([](Slice<const Volume> v) { sidebar_set(v); }); });
//   ...
//   unwatch_volumes(vw);
//
// Call watch_volumes and unwatch_volumes on the platform loop's thread (without a platform loop,
// use the delivery thread for both). changed runs there too;
// changes close together come as one call. Windows posts a refresh after registration, then uses
// WM_DEVICECHANGE (volume arrivals and removals) on a hidden window of its own thread, and
// GetLogicalDrives once a second (subst, net use). The last unwatch releases the window and stops
// the poll; the next watch starts both again. Linux: poll() on /proc/self/mountinfo; macOS: kqueue
// EVFILT_FS (mounts and unmounts). On those systems the watch stays for the rest of the process.
struct VolumeWatch;
VolumeWatch* watch_volumes(Fn<void()> changed);
// No calls after this returns (it may be called from changed).
void unwatch_volumes(VolumeWatch* vw);

enum class PlaceKind : u8 { Home, Desktop, Documents, Downloads, Pictures, Music, Videos };
struct Place {
  PlaceKind kind = PlaceKind::Home;
  Str name;  // "Home", "Desktop"... (English: the app localizes by kind)
  Str path;
};
// The user's folders that exist, in PlaceKind order, allocated from a.
Slice<const Place> places(Arena& a);

// ---------------------------------------------------------------------------------------------
// Types, names and order

enum class FileKind : u8 {
  File,  // nothing more specific known
  Folder,
  Text,
  Document,
  Spreadsheet,
  Presentation,
  Pdf,
  Image,
  Audio,
  Video,
  Archive,
  DiskImage,
  Code,
  Executable,
  Library,
  Font,
  Shortcut,
  Ebook,
};

struct FileType {
  FileKind kind = FileKind::File;
  Str name;  // "PNG image", "Text document"; for unknown extensions "XYZ file", for none "File"
};
// The type of a name by its extension (case-insensitive), from a built-in table: no I/O, thread
// safe. The name is static, except unknown extensions: then it is built in a.
FileType file_type(Arena& a, Str name, bool dir = false);
// The name the system gives the type: Windows' registered name for the extension ("Text
// Document"), looked up once per extension and kept; elsewhere file_type's. UI thread only.
Str system_type_name(Str name, bool dir = false);
// The extension without the dot ("png"; "" for none, ".bashrc" has none, "a.tar.gz" has "gz").
Str extension(Str name);

// File manager order: case-insensitive (ASCII, Latin, Greek, Cyrillic), digit runs by value
// ("file2" before "file10"), ties broken by bytes so the order is total. Negative, 0, positive.
i32 compare_names(Str a, Str b);

// Sorts entry pointers, stably (equal keys fall back to name order). Each name becomes a sort form
// once (bytes in compare_names order), so comparisons are an integer compare or a memcmp; merge
// sort, temporary memory from the heap. 100k entries: about 9 ms in listing order, 30 ms shuffled:
// big folders sort on a worker instead (ListOptions::sorted, list_sort).
void sort(Slice<const Entry*> items, const SortOptions& o = {});

// Calendar time in the local time zone, for showing an Entry's times.
struct LocalTime {
  i32 year = 0;
  u8 month = 0, day = 0;  // 1..12, 1..31
  u8 hour = 0, minute = 0, second = 0;
  u8 weekday = 0;  // 0 Sunday
};
LocalTime local_time(i64 unix_ns);

// ---------------------------------------------------------------------------------------------
// Paths (native separators: \ on Windows, / elsewhere)

#if IW_OS_WINDOWS
constexpr char kSeparator = '\\';
#else
constexpr char kSeparator = '/';
#endif
// dir + separator + name (no doubled separator), allocated from a.
Str path_join(Arena& a, Str dir, Str name);
// The last component ("C:\a\b.txt" gives "b.txt"; a root gives itself).
Str path_name(Str path);
// Everything before the last component ("C:\a\b.txt" gives "C:\a"; "C:\a" gives "C:\"; a root
// gives empty).
Str path_parent(Str path);
// Whether name is a valid single path component: non-empty, not "." or "..", no path separator or
// NUL, and on Windows not a trailing dot/space or DOS device name (CON, aux.txt, COM1).
// Example: if (!fs::valid_name(text)) { ... }
bool valid_name(Str name);

// Creates or replaces the file at path with data, blocking. Unlike file_write, Windows paths may
// be longer than MAX_PATH (absolute, or relative to the current directory). For small outputs
// such as screenshots, not for files the user is editing (no atomic replace: save_file).
bool write_file(Str path, Slice<const u8> data);

// ---------------------------------------------------------------------------------------------
// Whole files: documents the user edits, read and saved on a worker
//
//   struct Doc {
//     Str path;
//     fs::Entry disk;  // the file as read or last saved: the next save's expect
//   };
//   void open(Doc* d) {
//     fs::read_file(d->path, [d](const fs::FileResult& r) {
//       if (r.error != fs::Error::None) return show_error(fs::error_text(r.error));
//       load(d, r.data);
//       d->disk = r.entry;
//     });
//   }
//   void save(Doc* d, Slice<const u8> bytes) {
//     fs::save_file({.path = d->path, .data = bytes, .expect = &d->disk, .on_done = [d](const fs::FileResult& r) {
//       if (r.error == fs::Error::None) d->disk = r.entry;
//       else if (r.changed) ask_reload(d);          // another program wrote it: nothing was saved
//       else show_error(fs::error_text(r.error));  // the old file is intact
//     }});
//   }

struct FileResult {
  Error error = Error::None;
  u32 os_error = 0;  // the OS code behind error (GetLastError, errno)
  // save_file: Busy because the file is not as SaveOptions::expect says (another file now, gone,
  // or changed); nothing was written.
  bool changed = false;
  // The file read or saved, links followed: the flags, size, times and id of the file itself. No
  // name, so a copy may be kept (as the next save's expect).
  Entry entry;
  Slice<const u8> data;  // read_file: the bytes. Valid during the call
};

struct SaveOptions {
  Str path;              // absolute; copied
  Slice<const u8> data;  // copied
  // The file as read or last saved (FileResult::entry; copied): when the file is another one now,
  // is gone, or changed (kind, file id, size, modified time), the save fails with Busy and changed.
  // null: no check (a new file, Save As).
  const Entry* expect = nullptr;
  Fn<void(const FileResult&)> on_done;  // always called once, on the UI thread
};

// Saves a whole file so that a failure keeps the old one. The data goes to a hidden temporary beside
// the file (".iw-1f3a9c27b4d5e601.tmp"), is flushed to the disk, then takes the file's place in one
// rename: readers see the old bytes or the new ones, never a mix. The new file keeps what the old
// one carried (Windows: attributes, security, creation time, streams; POSIX: mode, extended
// attributes and ACLs, and the owner and group where this user may give them: alice:team 0664 saved
// by bob becomes bob:team 0664; the folder is fsynced after the rename). Any failure (NoSpace,
// AccessDenied, Busy) removes the temporary and leaves the file as it was. A crash or a kill between
// writing the temporary and the swap can leave that hidden temporary beside the file; the file
// itself stays intact.
// - A symbolic link at path stays a link: the file it leads to gets the new bytes (the temporary
//   goes beside that file). A link that leads nowhere fails with NotFound, and stays; with expect,
//   the file read is gone: Busy and changed.
// - Windows: a file that is a reparse point but no link (a cloud placeholder, a deduplicated file)
//   is saved as any file: the new one is a plain file and keeps what a file's would, its pin
//   included (always keep on this device, or free up space), but not the reparse point or a
//   placeholder's state (offline, recalls). Where the system cannot open such a file (no filter
//   for its tag), the new file keeps its attributes and creation time but not its security or
//   its streams.
// - A file with more than one name (hard links) is written in place instead, so every name reads
//   the new bytes: a full disk or a crash during that write can leave it partial.
// - expect is checked on the worker right before the swap: a write by another program between the
//   check and the swap is not caught (its bytes are replaced).
// - A read-only file, or one this process may not write (Windows: its DACL or integrity label;
//   POSIX: the mode bits that apply to this user, or ACLs), fails with AccessDenied though its
//   folder would allow the rename. A folder at path fails with Invalid, a pipe or a device with
//   Unsupported; with expect, either is another file now: Busy and changed.
void save_file(const SaveOptions& o);

// Reads a whole file (links followed) on a worker. FileResult::entry is taken before the bytes are
// read, so a change during the read leaves it older than the bytes: the next save's expect fails
// rather than overwrite that change unseen. A folder fails with Invalid; anything else but a regular
// file (POSIX: a pipe, a device), and a file of 4 GB or more, with Unsupported.
void read_file(Str path, Fn<void(const FileResult&)> on_done);

// ---------------------------------------------------------------------------------------------
// Tests

// True when nothing is in flight: every listing, watch and operation finished and was freed.
bool idle();
// Routes the posts that hand results to the UI thread through post instead of platform::post
// (null: back to platform::post), for tests without a platform loop.
void test_set_post(void (*post)(Fn<void()> task));

}  // namespace iw::fs
