# `ui/icons.h`

Built-in vector icon identifiers, name lookups, and window caption glyph IDs in `namespace iw::ui` and `namespace iw::ui::icons`. Public signatures share `u32` and `f32` (`base/core.h`) and `Str` (`base/str.h`).

Icons are stored as compact static path data in a `24 x 24` viewBox (`kIconGrid`) with `1.75`-unit default strokes and rasterized on demand into the shared glyph atlas so text and icons render in one texture batch. Name lookup tables (`icon_find`, `icon_name`) initialize lazily on first use on the UI thread and return static read-only `Str` views with zero per-call allocation.

```cpp
using IconId = u32;
```

Type alias for `u32` identifying an icon stored on `Element::icon` (`ui/dom.h`) and passed to `icon(...)` (`ui/tree.h`). `icons::None` (`0`) means no icon; canonical built-in icons occupy contiguous IDs `1..kIconCount`, and Windows caption glyphs occupy `0x3F00..0x3F07` (`icon_is_caption`).

Example (`type_IconId.inc`):

```cpp
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;

auto example(IconId id) {
  return icon_name(id);
}
```

Accepts an `IconId id` parameter and passes it to `icon_name(id)` to retrieve its canonical kebab-case string identifier (or an empty `Str` when `id` is `icons::None`, out of range, or a caption glyph ID).

```cpp
u32 const kIconCount;
```

`constexpr u32` equal to `icons::Count_ - 1`, giving the number of canonical built-in icons in `namespace iw::ui::icons`. Valid canonical `IconId` values run contiguously from `1` through `kIconCount` inclusive (`0` is `icons::None`), excluding caption glyphs (`>= 0x3F00`).

Example (`kIconCount.inc`):

```cpp
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;

auto example() { return kIconCount; }
```

Returns the compile-time constant `kIconCount` so callers can iterate over all canonical built-in icons (`1..kIconCount`) or size lookup tables cleanly without hardcoding a numeric total that changes when icons are added.

```cpp
f32 const kIconGrid;
```

`constexpr f32` equal to `24`, the square viewBox dimension (`24 x 24` design units) shared by all built-in icons (drawn with `1.75`-unit default strokes and an `18%` interior duotone tint on primary silhouettes).

Example (`kIconGrid.inc`):

```cpp
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;

auto example() { return kIconGrid; }
```

Returns the `24.f` design-grid constant `kIconGrid`, useful when scaling icon stroke widths, aligning vector strokes to pixel boundaries, or converting custom icon metrics between viewBox units and device pixels.

```cpp
IconId icon_find(Str name);
```

Looks up an icon by exact case-sensitive `Str` name in kebab-case (`"chevron-down"`) or PascalCase (`"ChevronDown"`), covering both canonical icons and compatibility aliases (`"loader-2"`, `"Loader2"`). Builds the static `HashMap` once on first call (UI thread only) and returns `icons::None` (`0`) for unknown names or caption glyph names.

Example (`icon_find.inc`):

```cpp
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  return icon_find("notes");
}
```

Queries the lazy name table via `icon_find("notes")`, returning `icons::None` (`0`) when no canonical icon or alias matches `"notes"`. Always compare against `icons::None` before rendering dynamic icon names from configuration or user data.

```cpp
Str icon_name(IconId id);
```

Returns the canonical kebab-case `Str` name (such as `"chevron-down"`) for `id` in `1..kIconCount`, pointing directly into static read-only storage. Returns an empty `Str` for `icons::None` (`0`), unknown IDs, and caption glyph IDs (`>= 0x3F00`). Alias constants share their target's `IconId` and return the canonical kebab-case name.

Example: `type_IconId.inc`, above.

```cpp
inline bool icon_is_caption(IconId id);
```

Inline predicate returning `true` when `id` is one of the 8 Windows caption button glyph IDs (`icons::CaptionMinimize <= id && id < icons::CaptionEnd_`, i.e., `0x3F00..0x3F07`), and `false` for `icons::None`, canonical icons (`1..kIconCount`), and unknown IDs.

Example (`icon_is_caption.inc`):

```cpp
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;

auto example(IconId id) {
  return icon_is_caption(id);
}
```

Calls `icon_is_caption(id)` to branch between regular `24 x 24` viewBox icons and Windows title-bar caption button glyphs (which render filled from system icon fonts or vector stand-ins without stroke-width styling).

```cpp
// Named IconId values in iw::ui::icons
None, Activity, AlarmClock, AppWindow, Archive, ArrowDown, ArrowDownWideNarrow,
ArrowLeft, ArrowRight, ArrowUp, ArrowUpDown, ArrowUpNarrowWide, ArrowUpRight, AtSign,
AudioWaveform, Award, BadgeCheck, Ban, Bell, Binary, Book,
BookOpen, Bookmark, Bot, Box, Braces, Calculator, Calendar,
CalendarDays, Camera, CaseSensitive, ChartArea, ChartBar, ChartColumn, ChartLine,
ChartPie, Check, CheckCheck, ChevronDown, ChevronLeft, ChevronRight, ChevronUp,
ChevronsLeft, ChevronsRight, ChevronsUpDown, Circle, CircleCheck, CircleCheckBig, CircleDot,
CircleExclamationPoint, CircleFadingArrowUp, CircleMinus, CirclePlus, CircleQuestionMark, CircleUserRound, CircleX,
Clipboard, ClipboardCheck, ClipboardCopy, ClipboardPaste, Clock, Cloud, Code,
CodeXml, Columns2, Command, Contrast, Copy, CornerDownLeft, CreditCard,
Database, Delete, Disc, DollarSign, Dot, Download, Ellipsis,
EllipsisVertical, Eraser, Expand, ExternalLink, Eye, EyeOff, FaceSlightlySmiling,
File, FileArchive, FileBox, FileCode, FileCog, FileImage, FileKey,
FileLock, FileMusic, FilePen, FilePlus, FileSpreadsheet, FileSymlink, FileTerminal,
FileText, FileType, FileVideoCamera, FileX, Files, Flag, Folder,
FolderClosed, FolderCode, FolderOpen, FolderPlus, FolderSearch, FolderSymlink, FolderTree,
FolderUp, Forward, Frame, Funnel, GalleryVerticalEnd, GitBranch, Globe,
Grip, GripHorizontal, GripVertical, Group, Hand, HardDrive, Hash,
Heading1, Heading2, Heading3, Heading4, Heart, Highlighter, House,
Image, ImagePlus, Inbox, Info, Italic, Key, Keyboard,
Languages, Laptop, Layers, LayoutDashboard, LayoutGrid, LetterB, LifeBuoy,
Lightbulb, Link, LinkBroken, LinkHorizontal, List, ListChecks, ListFilter, ListIndentDecrease,
ListIndentIncrease, ListOrdered, ListTodo, ListTree, Loader, LoaderCircle, Lock,
LockOpen, LogIn, LogOut, Mail, Map, MapPin, Maximize,
Maximize2, Menu, MessageCircle, MessageSquare, Mic, Minimize, Minimize2,
Minus, Monitor, Moon, MousePointer, Move, Network, NotebookPen,
OctagonX, Option, Package, Palette, PanelLeft, PanelLeftClose, PanelLeftOpen,
PanelRight, Paperclip, Pause, Pencil, Percent, Phone, Pilcrow,
Pin, Play, Plus, Popcorn, Power, Presentation, Printer,
Quote, Redo, Redo2, RefreshCcw, RefreshCw, RemoveFormatting, Replace,
Reply, RotateCcw, RotateCcwClock, RotateCw, Rows2, Save, Scissors,
Search, Send, SeparatorHorizontal, Server, Settings, Settings2, Share,
Share2, Shield, ShieldCheck, ShieldExclamationPoint, ShoppingCart, Shrink, Slash,
SlidersHorizontal, Smartphone, Sparkles, SpellCheck, Square, SquareCheck, SquareMinus,
SquarePen, SquarePlus, SquareTerminal, SquareX, Star, StickyNote, Strikethrough,
Subscript, Sun, SunMoon, Superscript, Table, Tag, Target,
Terminal, TextAlignCenter, TextAlignEnd, TextAlignJustify, TextAlignStart, TextCursorInput, TextQuote,
TextWrap, Timer, ToggleRight, Trash, TrendingDown, TrendingUp, TriangleExclamationPoint,
Type, Underline, Undo, Undo2, Upload, Usb, User,
UserPlus, UserRound, Users, Vault, Video, Volume2, VolumeX,
WandSparkles, Wifi, X, Zap, ZoomIn, ZoomOut
```

Canonical `IconId` enum constants in `namespace iw::ui::icons`: `icons::None` (`0`) represents the absence of an icon, followed by every built-in icon in alphabetical PascalCase order (`1..kIconCount`) from `icons::Activity` through `icons::ZoomOut`.

Example (`icon_IDs.inc`):

```cpp
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;

Str example() { return icon_name(icons::ChevronDown); }
```

Looks up the canonical kebab-case name of `icons::ChevronDown` via `icon_name(icons::ChevronDown)`, returning `"chevron-down"` from static read-only storage without heap allocation for serialization, debugging, or icon-picker search labels.

```cpp
// Named IconId values in iw::ui::icons
Verified = BadgeCheck, CurlyBraces = Braces, AreaChart = ChartArea, BarChartHorizontal = ChartBar, BarChart3 = ChartColumn, LineChart = ChartLine, PieChart = ChartPie,
CheckCircle2 = CircleCheck, CheckCircle = CircleCheckBig, AlertCircle = CircleExclamationPoint, CircleAlert = CircleExclamationPoint, MinusCircle = CircleMinus, PlusCircle = CirclePlus, HelpCircle = CircleQuestionMark,
CircleHelp = CircleQuestionMark, UserCircle2 = CircleUserRound, XCircle = CircleX, Code2 = CodeXml, Columns = Columns2, MoreHorizontal = Ellipsis, MoreVertical = EllipsisVertical,
Smile = FaceSlightlySmiling, Filter = Funnel, Home = House, Layers3 = Layers, Bold = LetterB, Unlink = LinkBroken, Link2 = LinkHorizontal,
Outdent = ListIndentDecrease, IndentDecrease = ListIndentDecrease, Indent = ListIndentIncrease, IndentIncrease = ListIndentIncrease, Loader2 = LoaderCircle, Unlock = LockOpen, XOctagon = OctagonX,
Sidebar = PanelLeft, SidebarClose = PanelLeftClose, SidebarOpen = PanelLeftOpen, History = RotateCcwClock, Rows = Rows2, ShieldAlert = ShieldExclamationPoint, Stars = Sparkles,
CheckSquare2 = SquareCheck, MinusSquare = SquareMinus, PenBox = SquarePen, Edit = SquarePen, PenSquare = SquarePen, PlusSquare = SquarePlus, TerminalSquare = SquareTerminal,
XSquare = SquareX, AlignCenter = TextAlignCenter, AlignRight = TextAlignEnd, AlignJustify = TextAlignJustify, Text = TextAlignStart, AlignLeft = TextAlignStart, WrapText = TextWrap,
Trash2 = Trash, AlertTriangle = TriangleExclamationPoint, TriangleAlert = TriangleExclamationPoint, User2 = UserRound, Wand2 = WandSparkles
```

Compatibility alias `constexpr IconId` constants in `namespace iw::ui::icons` mapping historical or alternate PascalCase names (such as `Verified = BadgeCheck`, `Loader2 = LoaderCircle`, `Home = House`, `AlertCircle = CircleExclamationPoint`, `Edit = SquarePen`, and `Trash2 = Trash`) directly to their canonical `IconId` values with identical runtime IDs and `icon_name` results.

Example (`icon_Aliases.inc`):

```cpp
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;

Str example() { return icon_name(icons::Verified); }
```

Passes the compatibility alias `icons::Verified` (`BadgeCheck`) to `icon_name`, returning the canonical kebab-case string `"badge-check"` because aliases evaluate to the exact same `IconId` integer as their target.

```cpp
// Named IconId values in iw::ui::icons
CaptionMinimize, CaptionMaximize, CaptionRestore, CaptionClose, Caption10Minimize, Caption10Maximize, Caption10Restore,
Caption10Close
```

Windows title-bar caption button glyph IDs in `namespace iw::ui::icons` starting at `0x3F00`: `CaptionMinimize`, `CaptionMaximize`, `CaptionRestore`, and `CaptionClose` (Windows 11 style), plus `Caption10Minimize`, `Caption10Maximize`, `Caption10Restore`, and `Caption10Close` (Windows 10 style). On Windows they read glyphs from the system icon fonts on first use and fall back to matching vector paths where unavailable; stroke width and `IconPaint` do not apply.

Example (`icon_Caption.inc`):

```cpp
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;

constexpr IconId close_button = icons::CaptionClose;
```

Stores `icons::CaptionClose` in a compile-time `constexpr IconId close_button`, ready to pass to `icon("size-[10px]", close_button)` inside custom window title bars (`ui/components/titlebar.h`) to render the native Windows 11 close glyph.
