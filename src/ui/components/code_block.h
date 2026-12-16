#pragma once
#include "text/syntax.h"
#include "ui/icons.h"
#include "ui/layout.h"
#include "ui/text_input.h"
#include "ui/tree.h"

namespace iw::ui {

// static constexpr CodeFile files[] = {{"main.go", syntax::Lang::Go, "package main", {}}};
// return CodeBlock({.files={files,1}, .title="Example", .numbers=true});
// Source and file views must stay immutable while the props are live; use static data, app
// state, or alloc/str in the parent render, never function-local buffers.
struct CodeFile {
  Str filename;
  syntax::Lang language;
  Str source;
  Slice<const u32> highlighted;  // sorted, one-based line numbers
};
struct CodeBlockProps {
  Slice<const CodeFile> files;  // immutable for the lifetime of these props
  Str title;
  bool numbers = false;
  bool light_surface = false;  // force the light inks inside a dark parent
  bool operator==(const CodeBlockProps& o) const {
    return files.data == o.files.data && files.len == o.files.len && detail::same_view(title, o.title) &&
           numbers == o.numbers && light_surface == o.light_surface;
  }
};

namespace code_detail {
struct CodeLine {
  u32 start = 0;
  syntax::LineState end;
  u32 run_start=0, run_count=0, run_cap=0;
  bool has_runs = false;
  u64 revision = 0;
};
struct FileCache {
  String source;
  Array<CodeLine> lines;
  Array<text::ColorRun> run_pool;
  Array<text::ColorRun> pending_runs;
  Array<syntax::Span> scratch;
  syntax::Lang lang{};
  bool light_surface = false;
  u32 known = 0;
  u64 version = 0;
  u64 shape = 0;  // row identities at and after a splice may have shifted
  Str line(u32 i) const {
    u32 start = lines[i].start;
    u32 end = i+1 < lines.len ? lines[i+1].start-1 : (u32)source.len();
    if (end > start && source.str()[end-1] == '\r') end--;
    return sub(source.str(),start,end-start);
  }
  u32 containing(u32 byte) const {
    u32 lo = 0, hi = lines.len;
    while (lo+1 < hi) {
      u32 mid = lo+(hi-lo)/2;
      if (lines[mid].start <= byte) lo = mid; else hi = mid;
    }
    return lo;
  }
  syntax::LineState scan(u32 i, bool runs) {
    auto& entry = lines[i];
    scratch.clear();
    auto state = syntax::highlight_line(lang,i ? lines[i-1].end : syntax::LineState{},line(i),0,runs ? &scratch : nullptr);
    if (runs) {
      entry.revision = version;
      pending_runs.clear();
      syntax::code_runs(line(i), scratch.slice(), 0, light_surface, &pending_runs);
      if (pending_runs.len>entry.run_cap) {
        entry.run_start=run_pool.len;
        entry.run_cap=max(pending_runs.len,entry.run_cap*2);
        run_pool.push_uninit(entry.run_cap);
      }
      entry.run_count=pending_runs.len;
      if(entry.run_count) memcpy(run_pool.data+entry.run_start,pending_runs.data,entry.run_count*sizeof(text::ColorRun));
      entry.has_runs = true;
    }
    return state;
  }
  void update(const CodeFile& f,bool light) {
    Str old = source.str(), next = f.source;
    bool reset = !lines.len || lang != f.language || light_surface != light;
    light_surface=light;
    u32 common = (u32)min(old.len(),next.len()), pre = 0, suffix = 0;
    if (!reset) {
      while (common-pre >= 64 && !memcmp(old.ptr+pre,next.ptr+pre,64)) pre += 64;
      while (pre < common && old[pre] == next[pre]) pre++;
      if (pre == old.len() && pre == next.len()) return;
      while (common-pre-suffix >= 64 && !memcmp(old.end()-suffix-64,next.end()-suffix-64,64)) suffix += 64;
      while (suffix < common-pre && old[old.len()-suffix-1] == next[next.len()-suffix-1]) suffix++;
    }
    lang = f.language;
    version++;
    if (reset) { lines.clear(); run_pool.clear(); lines.emplace(); known = 0; }
    u32 first = containing(pre), last = reset ? 0 : containing((u32)old.len()-suffix);
    u32 added = 0;
    for (u32 j = pre; j < next.len()-suffix; j++) added += next[j] == '\n';
    u32 old_known = known, erased = last-first;
    if (added < erased) lines.remove_range(first+1+added,last+1);
    if (added > erased) {
      u32 n = lines.len, grow = added-erased;
      lines.resize(n+grow);
      for (u32 i = n; i > last+1; i--) lines[i-1+grow] = move(lines[i-1]);
    }
    u32 i = first;
    for (u32 j = pre; j < next.len()-suffix; j++) if (next[j] == '\n') lines[++i].start = j+1;
    if (old.len() != next.len())
      for (u32 j = i+1; j < lines.len; j++) lines[j].start += (u32)next.len()-(u32)old.len();
    if (reset || added != erased) shape = version;
    if (!reset && old.len() == next.len())
      memcpy(source.buf.data+pre,next.ptr+pre,next.len()-pre-suffix);
    else { source.clear(); source.append(next); }
    for (u32 j = first; j <= i; j++) lines[j].has_runs = false;
    if (old_known <= first) return;
    known = old_known > last ? old_known-erased+added : first;
    for (u32 j = first; j < known; j++) {
      auto state = scan(j,lines[j].has_runs);
      bool same = j >= i && state == lines[j].end;
      lines[j].end = move(state);
      if (same && (j > i || added == erased)) break;
    }
  }
  const CodeLine& visible(u32 i) {
    while (known <= i) {
      lines[known].end = scan(known,known == i);
      known++;
    }
    if (!lines[i].has_runs) lines[i].end = scan(i,true);
    return lines[i];
  }
};
struct RowProps {
  FileCache* cache;
  u64 revision;
  u32 index;
  u32 flags;
  bool operator==(const RowProps&) const = default;
};
inline Node* Row(const RowProps& p) {
  u32 i = p.index;
  auto& cache = *p.cache;
  const auto& entry = cache.lines[i];
  // Right-align within a field of actual mono glyph advances, rather than rounding
  // each digit to eight CSS pixels. The gutter still reserves that fixed width.
  Node* number = (p.flags & 1) ? txt((p.flags & 2) ?
                                    Str("w-(--code-gutter) shrink-0 select-none whitespace-pre border-e border-border pe-2.5 me-3.5 tabular-nums text-foreground") :
                                    Str("w-(--code-gutter) shrink-0 select-none whitespace-pre border-e border-border pe-2.5 me-3.5 tabular-nums text-muted-foreground/70"),fmt("%*u",(int)(p.flags>>2),i+1))
                                  ->aria("hidden","true") : nullptr;
  return div((p.flags & 2) ? Str("flex h-5 shrink-0 items-start border-s-2 border-primary-text bg-primary-text/[0.06] ps-2.5")
                               : Str("flex h-5 shrink-0 items-start border-s-2 border-transparent ps-2.5"),
                number,txt("shrink-0 whitespace-pre pe-4",cache.line(i),
                               {entry.run_count ? cache.run_pool.data+entry.run_start : nullptr,entry.run_count}));
}
struct BodyProps {
  FileCache* cache;
  u64 version;
  Slice<const u32> marks;
  Str id, label;
  bool numbers, expanded;
  bool operator==(const BodyProps& o) const {
    return cache == o.cache && version == o.version && marks.data == o.marks.data && marks.len == o.marks.len &&
           id == o.id && label == o.label && numbers == o.numbers && expanded == o.expanded;
  }
};
inline Node* Body(const BodyProps& p) {
  auto window = use_state(0u);
  auto& cache = *p.cache;
  constexpr u32 height = 20, overscan = 4;
  u32 count = (p.expanded ? 48u : 24u)+2*overscan;
  u32 first = min(window.get(),cache.lines.len-1), stop = min(cache.lines.len,first+count);
  auto spacer = [&](u32 n) -> Node* {
    return n ? div("shrink-0 h-(--code-gap)")->var("--code-gap",fmt("%upx",n*height)) : nullptr;
  };
  Node** rows = alloc<Node*>(stop-first+2);
  u32 n = 0;
  if (first) rows[n++] = spacer(first);
  auto marks=p.marks;
#if IW_DEBUG
  for (u32 j=0;j<marks.len;j++) {
    if (!marks[j] || marks[j]>cache.lines.len || (j && marks[j]<=marks[j-1])) {
      log_info("CodeBlock: highlighted[%u]=%u is invalid in a %u-line panel; pass strictly increasing one-based line numbers (ignoring highlights)",
               j,marks[j],cache.lines.len);
      marks={};break;
    }
  }
#endif
  u32 mark = 0, hi = (u32)marks.len;
  u32 digits=1; for(u32 v=cache.lines.len;v>=10;v/=10) digits++;
  while (mark < hi) { u32 mid = mark+(hi-mark)/2; if (marks[mid] < first+1) mark = mid+1; else hi = mid; }
  for (u32 i = first; i < stop; i++) {
    const auto& entry = cache.visible(i);
    bool marked = mark < marks.len && marks[mark] == i+1;
    if (marked) mark++;
    rows[n++] = component(Row,{&cache,max(cache.shape,entry.revision),i,(u32)p.numbers | (u32)marked << 1 | digits << 2})->key(i+1);
  }
  if (stop < cache.lines.len) rows[n++] = spacer(cache.lines.len-stop);
  auto* panel = div("max-h-(--code-height) w-full select-text overflow-auto scrollbar-thin scroll-fade-r font-mono text-[13px] leading-5",
                       div("flex min-w-full w-fit flex-col py-0", Slice<Node*>(rows, n)))
                    ->var("--code-height", p.expanded ? Str("960px") : Str("480px"))
                    ->var("--code-gutter", fmt("%upx", 12 + 8 * digits))
                    ->attr("id", p.id)
                    ->tab_index(0)
                    ->on(EventType::Scroll, [window, lines = cache.lines.len](Event& e) {
                      f32 sy = e.current ? e.current->scroll().y : 0.f;
                      u32 top = 0;
                      if (__builtin_isfinite(sy) && sy > 0.f) {
                        f64 row = (f64)sy / (f64)height;
                        top = row >= (f64)lines ? lines : (u32)row;
                      }
                      window.set(top > overscan ? top - overscan : 0);
                    });
  if (p.label.len()) panel->role("tabpanel")->aria("labelledby",p.label);
  return panel;
}
struct CopyAction {
  Str source;
  bool operator==(const CopyAction& o) const { return detail::same_view(source, o.source); }
};
inline Node* CopyButton(const CopyAction& action) {
  auto feedback = use_state(0u);
  use_timeout([feedback] { feedback.set(0); }, feedback.get() ? 2000 : -1, feedback.get());
  Str copy_label = feedback.get() ? Str("Copied") : Str("Copy code");
  return el(Tag::Button, "group/copy relative flex size-5 shrink-0 items-center justify-center rounded text-muted-foreground hover:text-foreground focus-visible:outline-none focus-visible:ring-2 focus-visible:ring-ring select-none",
                     icon("size-3", feedback.get() ? icons::Check : icons::Copy),
                     txt("pointer-events-none absolute end-0 top-full z-20 mt-1 hidden whitespace-nowrap rounded-none border border-border bg-popover px-2 py-1 text-xs text-popover-foreground shadow-sm group-hover/copy:block group-focus-visible/copy:block",copy_label)->aria("hidden","true"))
                   ->attr("type", "button")
                   ->attr("title",copy_label)->aria("label",copy_label)
                   ->aria("live", "polite")
                   ->on_click([doc=document(),source=action.source,feedback] {
                     TextInput* input = doc->text_input;
                     if (input && input->host.clipboard_write &&
                         input->host.clipboard_write(source, platform::Selection::Clipboard))
                       feedback.set(feedback.get() + 1);
                   });
}
inline Node* CodeBlock(const CodeBlockProps& p) {
  auto tab = use_state(0u);
  auto expanded = use_state(false);
  Str id = use_id();
  auto caches = use_ref(Array<code_detail::FileCache>{});
  if (!p.files.len) return nullptr;
  u32 count = (u32)p.files.len, active = min(tab.get(), count - 1);
  const CodeFile& file = p.files[active];
  Node* copy=component(code_detail::CopyButton,{file.source})->key(active);
  Str panel = fmt("%.*s-panel", (int)id.len(), id.ptr);
  auto tab_id = [&](u32 i) { return fmt("%.*s-tab-%u", (int)id.len(), id.ptr, i); };
  Node* tabs = nullptr;
  if (count > 1) {
    auto triggers = repeat(count, [&](u32 i) {
      auto activate = [tab,i] { tab.set(i); };
      Str classes = i == active ? Str("inline-flex h-6 items-center justify-center border-b-2 border-primary-text px-2 text-xs font-medium text-foreground focus-visible:outline-none focus-visible:ring-2 focus-visible:ring-ring")
                                : Str("inline-flex h-6 items-center justify-center border-b-2 border-transparent px-2 text-xs text-muted-foreground hover:text-foreground focus-visible:outline-none focus-visible:ring-2 focus-visible:ring-ring");
      return el(Tag::Button, classes, syntax::lang_label(p.files[i].language))
          ->role("tab")->attr("type", "button")->attr("id", tab_id(i))->aria("controls", panel)
          ->aria("selected", i == active ? Str("true") : Str("false"))->tab_index(i == active ? 0 : -1)
          ->on_focus(activate)->on_click(activate)->on_key_down([u = &current_ui()](Event& e) {
            using platform::Key;
            Element* t = e.current;
            Element* row = t->parent;
            Key k = e.key;
            if (detail::is_rtl(row) && (k == Key::Left || k == Key::Right)) k = k == Key::Left ? Key::Right : Key::Left;
            if (k == Key::Home) t = row->first;
            else if (k == Key::End) t = row->last;
            else if (k == Key::Left) t = t->prev ? t->prev : row->last;
            else if (k == Key::Right) t = t->next ? t->next : row->first;
            else return;
            e.prevent_default();
            u->focus(t);
          });
    });
    tabs = div("flex shrink-0 items-center gap-1", triggers)->role("tablist")->aria("label", "Language");
  }
  auto& store = *caches.ptr();
  store.resize(count);
  auto& cache = store[active];
  cache.update(file,p.light_surface);
  Node* body = component(code_detail::Body, {&cache,cache.version,file.highlighted,panel,count > 1 ? tab_id(active) : Str(),p.numbers,expanded.get()})->key(active);
  Node* expand = cache.lines.len > 24 ? el(Tag::Button,"rounded-none px-2 py-0.5 text-[11px] font-medium text-muted-foreground hover:bg-accent hover:text-foreground focus-visible:outline-none focus-visible:ring-2 focus-visible:ring-ring",
                                              expanded.get() ? Str("Collapse") : Str("Expand"))
      ->aria("expanded",expanded.get() ? Str("true") : Str("false"))->aria("controls",panel)
      ->on_click([expanded]{expanded.set(!expanded.get());}) : nullptr;
  Node* lang_badge = count == 1 ? txt("shrink-0 font-mono text-[11px] font-medium tracking-[0.02em] text-muted-foreground/85",
                                          syntax::lang_name(file.language))
                                      ->data("slot", "code-block-lang")
                                : nullptr;
  return div("flex w-full min-w-0 flex-col overflow-hidden rounded-none border border-border bg-code text-foreground",
           div("flex h-8 shrink-0 select-none items-center gap-2 border-b border-border/60 bg-code px-3",
                  icon("size-3.5 shrink-0 text-muted-foreground",icons::FileCode),
                  div("flex min-w-0 flex-1 items-baseline gap-2 overflow-hidden",
                      lang_badge,
                      p.title.len() ? txt("shrink-0 text-xs font-medium text-foreground",p.title) : nullptr,
                      file.filename.len() ? txt("truncate font-mono text-[11px] text-muted-foreground",file.filename) : nullptr),
                  tabs,expand,copy)->data("slot", "code-block-header"),
           body)
      ->data("slot", "code-block");
}

}  // namespace code_detail

inline constexpr LibraryComponent<code_detail::CodeBlock> CodeBlock{};

}  // namespace iw::ui
