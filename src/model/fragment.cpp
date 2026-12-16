// Fragment: persistent B-tree of child nodes (port of the chunk tree in inkwell-ts model.ts).
// Small fragments (inline content) are a single leaf; large ones (a document with 100k blocks)
// get O(log n) child lookup, position lookup and splicing, so an edit never copies the sibling
// list of a big container.
#include "model/model.h"

namespace iw::model {

NodeRef node_with_text(const Node* node, Str text);
NodeRef node_joined_text(Slice<const Node* const> run);

namespace {

// Small vector for temporary chunk and node lists (inline storage, heap beyond).
template<typename T, u32 N = 40> struct SmallVec {
  T* data;
  u32 len = 0;
  u32 cap = N;
  T inline_[N];

  SmallVec() : data(inline_) {}
  SmallVec(const SmallVec&) = delete;
  SmallVec& operator=(const SmallVec&) = delete;
  ~SmallVec() {
    if (data != inline_) heap_free(data);
  }
  void reserve(u32 n) {
    if (n <= cap) return;
    u32 c = max(n, cap * 2);
    T* d = (T*)heap_alloc(sizeof(T) * c);
    memcpy((void*)d, (const void*)data, sizeof(T) * len);
    if (data != inline_) heap_free(data);
    data = d;
    cap = c;
  }
  void push(T v) {
    if (len == cap) reserve(len + 1);
    u32 n = len;
    data[n] = v;
    len = n + 1;
  }
  T& operator[](u32 i) {
    IW_ASSERT(i < len);
    return data[i];
  }
  T* begin() { return data; }
  T* end() { return data + len; }
  // Replaces count items at at with the given ones.
  void splice(u32 at, u32 count, const T* items, u32 n) {
    IW_ASSERT(at + count <= len);
    if (n > count) reserve(len + n - count);
    memmove((void*)(data + at + n), (const void*)(data + at + count), sizeof(T) * (len - at - count));
    memcpy((void*)(data + at), (const void*)items, sizeof(T) * n);
    len = len + n - count;
  }
};

using ChunkList = SmallVec<const Chunk*>;  // owned references
using NodeList = SmallVec<const Node*>;    // borrowed unless noted

usize chunk_bytes(u32 width) { return sizeof(Chunk) + (usize)width * sizeof(void*); }

Chunk* chunk_alloc(u8 height, u32 width) {
  Chunk* c = (Chunk*)mem_alloc(chunk_bytes(width));
  c->rc = 1;
  c->height = height;
  c->pad = 0;
  c->width = (u16)width;
  c->count = 0;
  c->size = 0;
  perf_count(Counter::Chunk);
  return c;
}

// A leaf with the given nodes (retained).
const Chunk* make_leaf(const Node* const* items, u32 n) {
  IW_ASSERT(n > 0 && n <= 0xFFFF);
  Chunk* c = chunk_alloc(0, n);
  const Node** out = (const Node**)(c + 1);
  u32 size = 0;
  for (u32 i = 0; i < n; i++) {
    out[i] = items[i];
    retain(items[i]);
    size += items[i]->size_;
  }
  c->size = size;
  c->count = n;
  return c;
}

// A branch over the given chunks (retained).
const Chunk* make_branch(const Chunk* const* kids, u32 n) {
  IW_ASSERT(n > 0 && n <= 0xFFFF);
  Chunk* c = chunk_alloc((u8)(kids[0]->height + 1), n);
  const Chunk** out = (const Chunk**)(c + 1);
  u32 size = 0, count = 0;
  for (u32 i = 0; i < n; i++) {
    out[i] = kids[i];
    retain(kids[i]);
    size += kids[i]->size;
    count += kids[i]->count;
  }
  c->size = size;
  c->count = count;
  return c;
}

void release_all(ChunkList& list) {
  for (const Chunk* c : list) release(c);
  list.len = 0;
}

// Group boundaries: ceil(len / max) groups of near-equal length (end of group i is round(i*len/n)).
u32 group_count(u32 len, u32 max) { return (len + max - 1) / max; }
u32 group_end(u32 i, u32 len, u32 n) { return (u32)(((u64)2 * i * len + n) / ((u64)2 * n)); }

// Leaves over items (borrowed), appended to out as owned references.
void leaves_from(const Node* const* items, u32 len, ChunkList& out) {
  if (len == 0) return;
  if (len <= (u32)kLeafMax) {
    out.push(make_leaf(items, len));
    return;
  }
  u32 n = group_count(len, kLeafMax);
  u32 pos = 0;
  for (u32 i = 1; i <= n; i++) {
    u32 end = group_end(i, len, n);
    out.push(make_leaf(items + pos, end - pos));
    pos = end;
  }
}

// Branches over chunks (borrowed), appended to out as owned references.
void branches_from(const Chunk* const* kids, u32 len, ChunkList& out) {
  if (len == 0) return;
  if (len <= (u32)kBranchMax) {
    out.push(make_branch(kids, len));
    return;
  }
  u32 n = group_count(len, kBranchMax);
  u32 pos = 0;
  for (u32 i = 1; i <= n; i++) {
    u32 end = group_end(i, len, n);
    out.push(make_branch(kids + pos, end - pos));
    pos = end;
  }
}

// One root over chunks of equal height (consumes the list's references).
const Chunk* build_level(ChunkList& chunks) {
  while (chunks.len > (u32)kBranchMax) {
    ChunkList next;
    branches_from(chunks.data, chunks.len, next);
    release_all(chunks);
    for (const Chunk* c : next) chunks.push(c);
    next.len = 0;
  }
  if (chunks.len == 1) {
    const Chunk* c = chunks[0];
    chunks.len = 0;
    return c;
  }
  const Chunk* root = make_branch(chunks.data, chunks.len);
  release_all(chunks);
  return root;
}

const Chunk* build_tree(const Node* const* items, u32 len) {
  if (len == 0) return nullptr;
  if (len <= (u32)kLeafMax) return make_leaf(items, len);
  ChunkList leaves;
  leaves_from(items, len, leaves);
  return build_level(leaves);
}

const Node* chunk_at(const Chunk* c, u32 index) {
  while (c->height) {
    const Chunk* const* kids = c->kids();
    for (u32 k = 0;; k++) {
      const Chunk* kid = kids[k];
      if (index < kid->count) {
        c = kid;
        break;
      }
      index -= kid->count;
    }
  }
  return c->items()[index];
}

void collect_chunk(const Chunk* c, u32 from, u32 to, NodeList& out) {
  if (c->height == 0) {
    for (u32 i = from; i < to; i++) out.push(c->items()[i]);
    return;
  }
  u32 start = 0;
  for (u32 k = 0; k < c->width && start < to; k++) {
    const Chunk* kid = c->kids()[k];
    u32 end = start + kid->count;
    if (end > from) collect_chunk(kid, from > start ? from - start : 0, min(kid->count, to - start), out);
    start = end;
  }
}

// Merges two adjacent chunks of list when they fit in one, or rebalances them when one is nearly
// empty (list holds owned references).
void merge_at(ChunkList& list, u32 at) {
  const Chunk* a = list[at];
  const Chunk* b = list[at + 1];
  u32 maxw = a->height == 0 ? (u32)kLeafMax : (u32)kBranchMax;
  u32 total = (u32)a->width + b->width;
  if (total > maxw && a->width >= maxw >> 2 && b->width >= maxw >> 2) return;
  SmallVec<const void*, 64> all;
  for (u32 i = 0; i < a->width; i++) all.push(a->height ? (const void*)a->kids()[i] : (const void*)a->items()[i]);
  for (u32 i = 0; i < b->width; i++) all.push(b->height ? (const void*)b->kids()[i] : (const void*)b->items()[i]);
  bool leaf = a->height == 0;
  const Chunk* repl[2];
  u32 nrepl;
  if (total <= maxw) {
    repl[0] = leaf ? make_leaf((const Node* const*)all.data, total) : make_branch((const Chunk* const*)all.data, total);
    nrepl = 1;
  } else {
    u32 half = total >> 1;
    repl[0] = leaf ? make_leaf((const Node* const*)all.data, half) : make_branch((const Chunk* const*)all.data, half);
    repl[1] = leaf ? make_leaf((const Node* const*)all.data + half, total - half)
                   : make_branch((const Chunk* const*)all.data + half, total - half);
    nrepl = 2;
  }
  release(a);
  release(b);
  list.splice(at, 2, repl, nrepl);
}

// Replaces items [from, to) of c with ins. Appends the chunks (height of c) that replace it to out.
void splice_chunk(const Chunk* c, u32 from, u32 to, const Node* const* ins, u32 nins, ChunkList& out) {
  if (c->height == 0) {
    NodeList items;
    items.reserve(c->width - (to - from) + nins);
    for (u32 i = 0; i < from; i++) items.push(c->items()[i]);
    for (u32 i = 0; i < nins; i++) items.push(ins[i]);
    for (u32 i = to; i < c->width; i++) items.push(c->items()[i]);
    leaves_from(items.data, items.len, out);
    return;
  }
  const Chunk* const* kids = c->kids();
  u32 a = 0, a_start = 0;
  if (from == to) {
    while (a < c->width - 1u && from > a_start + kids[a]->count) a_start += kids[a++]->count;
  } else {
    while (from >= a_start + kids[a]->count) a_start += kids[a++]->count;
  }
  u32 b = a, b_start = a_start;
  if (to > from)
    while (to > b_start + kids[b]->count) b_start += kids[b++]->count;
  ChunkList list;
  for (u32 i = 0; i < a; i++) {
    retain(kids[i]);
    list.push(kids[i]);
  }
  i32 seam_lo = (i32)list.len - 1;
  if (a == b) {
    splice_chunk(kids[a], from - a_start, to - a_start, ins, nins, list);
  } else {
    splice_chunk(kids[a], from - a_start, kids[a]->count, ins, nins, list);
    splice_chunk(kids[b], 0, to - b_start, nullptr, 0, list);
  }
  i32 seam_hi = (i32)list.len;
  for (u32 i = b + 1; i < c->width; i++) {
    retain(kids[i]);
    list.push(kids[i]);
  }
  for (i32 i = min(seam_hi, (i32)list.len - 2); i >= max(seam_lo, 0); i--) merge_at(list, (u32)i);
  branches_from(list.data, list.len, out);
  release_all(list);
}

// The root for the chunks a splice produced (consumes the references).
const Chunk* root_from(ChunkList& chunks) {
  if (chunks.len == 0) return nullptr;
  const Chunk* root = chunks.len == 1 ? chunks[0] : build_level(chunks);
  chunks.len = 0;
  while (root->height && root->width == 1) {
    const Chunk* kid = root->kids()[0];
    retain(kid);
    release(root);
    root = kid;
  }
  if (root->height && root->count <= (u32)kLeafMax) {
    NodeList items;
    collect_chunk(root, 0, root->count, items);
    const Chunk* leaf = make_leaf(items.data, items.len);
    release(root);
    root = leaf;
  }
  return root;
}

const Chunk* replace_at(const Chunk* c, u32 index, const Node* node) {
  if (c->height == 0) {
    Chunk* out = chunk_alloc(0, c->width);
    const Node** items = (const Node**)(out + 1);
    for (u32 i = 0; i < c->width; i++) {
      items[i] = i == index ? node : c->items()[i];
      retain(items[i]);
    }
    out->count = c->count;
    out->size = c->size - c->items()[index]->size_ + node->size_;
    return out;
  }
  const Chunk* const* kids = c->kids();
  for (u32 k = 0;; k++) {
    const Chunk* kid = kids[k];
    if (index < kid->count) {
      const Chunk* updated = replace_at(kid, index, node);
      Chunk* out = chunk_alloc(c->height, c->width);
      const Chunk** nk = (const Chunk**)(out + 1);
      for (u32 i = 0; i < c->width; i++) {
        if (i == k) {
          nk[i] = updated;  // takes the fresh reference
        } else {
          nk[i] = kids[i];
          retain(kids[i]);
        }
      }
      out->count = c->count;
      out->size = c->size - kid->size + updated->size;
      return out;
    }
    index -= kid->count;
  }
}

i32 offset_at_chunk(const Chunk* c, u32 index) {
  i32 pos = 0;
  while (c->height) {
    const Chunk* const* kids = c->kids();
    for (u32 k = 0;; k++) {
      const Chunk* kid = kids[k];
      if (index < kid->count) {
        c = kid;
        break;
      }
      index -= kid->count;
      pos += (i32)kid->size;
    }
  }
  for (u32 i = 0; i < index; i++) pos += (i32)c->items()[i]->size_;
  return pos;
}

// Walks a chunk tree one item at a time, forward or backward, and can jump over a whole chunk.
// Used to diff two versions of a fragment in O(changed chunks * height).
struct ChunkCursor {
  i32 dir;
  const Chunk* path[24];
  i32 at[24];
  i32 leaf = -1;  // depth of the current leaf, -1 once past the last item
  u32 done = 0;

  ChunkCursor(const Chunk* root, i32 d) : dir(d) {
    if (root && root->count) descend(root, 0);
  }
  void descend(const Chunk* c, i32 d) {
    for (;;) {
      i32 first = dir > 0 ? 0 : (i32)c->width - 1;
      path[d] = c;
      at[d] = first;
      if (c->height == 0) {
        leaf = d;
        return;
      }
      c = c->kids()[first];
      d++;
    }
  }
  const Node* item() const { return path[leaf]->items()[at[leaf]]; }
  i32 start_depth() const {
    i32 d = leaf + 1;
    if (dir > 0)
      while (d > 0 && at[d - 1] == 0) d--;
    else
      while (d > 0 && at[d - 1] == (i32)path[d - 1]->width - 1) d--;
    return d;
  }
  void step(i32 d) {
    for (; d >= 0; d--) {
      const Chunk* c = path[d];
      i32 k = at[d] + dir;
      if (k >= 0 && k < (i32)c->width) {
        at[d] = k;
        if (c->height) descend(c->kids()[k], d + 1);
        return;
      }
    }
    leaf = -1;
  }
  void next() {
    done++;
    step(leaf);
  }
  void skip(i32 d) {
    done += path[d]->count;
    step(d - 1);
  }
};

// Fast path for two versions of one tree after a local edit: equal heights and the same chunks
// except along the edited path. Skips equal kids by pointer and descends into the first differing
// pair. Returns the shared count, or -1 when a shared run reaches the end of one side's chunk (the
// chunks may stop lining up there) and the cursor walk has to decide.
static i64 shared_edge_lined_up(const Chunk* a, const Chunk* b, i32 dir, u32 maxn) {
  u64 n = 0;
  while (a->height == b->height) {
    u32 wa = a->width, wb = b->width, w = min(wa, wb), k = 0;
    if (a->height == 0) {
      const Node* const* ia = a->items();
      const Node* const* ib = b->items();
      if (dir > 0)
        while (k < w && ia[k] == ib[k]) k++;
      else
        while (k < w && ia[wa - 1 - k] == ib[wb - 1 - k]) k++;
      return k == w ? -1 : (i64)(n + k);
    }
    const Chunk* const* ka = a->kids();
    const Chunk* const* kb = b->kids();
    const Chunk* x = nullptr;
    const Chunk* y = nullptr;
    for (; k < w; k++) {
      x = ka[dir > 0 ? k : wa - 1 - k];
      y = kb[dir > 0 ? k : wb - 1 - k];
      if (x != y) break;
      n += x->count;
      if (n >= maxn) return (i64)maxn;
    }
    if (k == w) return -1;
    a = x;
    b = y;
  }
  return -1;
}

u32 shared_edge(const Chunk* a, const Chunk* b, i32 dir, u32 maxn) {
  if (a == b) return min(a ? a->count : 0u, maxn);
  if (!a || !b) return 0;
  if (a->height == 0 && b->height == 0) {
    const Node* const* ia = a->items();
    const Node* const* ib = b->items();
    u32 n = 0;
    if (dir > 0)
      while (n < maxn && ia[n] == ib[n]) n++;
    else
      while (n < maxn && ia[a->width - 1 - n] == ib[b->width - 1 - n]) n++;
    return n;
  }
  i64 fast = shared_edge_lined_up(a, b, dir, maxn);
  if (fast >= 0) return min((u32)fast, maxn);
  ChunkCursor ca(a, dir), cb(b, dir);
  // The trees are balanced, so a chunk's height fixes its depth: compare chunks of equal height
  // that both begin at the current item, largest first.
  while (ca.done < maxn && ca.leaf >= 0 && cb.leaf >= 0) {
    i32 la = ca.leaf, lb = cb.leaf;
    i32 h = min(la - ca.start_depth(), lb - cb.start_depth());
    for (; h >= 0; h--) {
      const Chunk* chunk = ca.path[la - h];
      if (chunk == cb.path[lb - h] && ca.done + chunk->count <= maxn) break;
    }
    if (h >= 0) {
      ca.skip(la - h);
      cb.skip(lb - h);
      continue;
    }
    if (ca.item() != cb.item()) break;
    ca.next();
    cb.next();
  }
  return min(ca.done, maxn);
}

}  // namespace

void retain(const Chunk* c) { c->rc++; }

void release(const Chunk* c) {
  if (--c->rc) return;
  if (c->height == 0) {
    for (u32 i = 0; i < c->width; i++) release(c->items()[i]);
  } else {
    for (u32 i = 0; i < c->width; i++) release(c->kids()[i]);
  }
  mem_free((void*)c, chunk_bytes(c->width));
}

// ------------------------------------------------------------------------------------------
// Fragment

static Fragment fragment_adopt(const Chunk* root) {
  Fragment f;
  f.root = root;
  return f;
}

Fragment Fragment::from_array(Slice<const Node* const> nodes) {
  if (nodes.len == 0) return Fragment();
  // Join adjacent text nodes with equal markup.
  bool joins = false;
  for (usize i = 1; i < nodes.len && !joins; i++)
    joins = nodes[i]->is_text() && nodes[i - 1]->is_text() && nodes[i - 1]->same_markup(nodes[i]);
  if (!joins) return fragment_adopt(build_tree(nodes.data, (u32)nodes.len));
  // Each run is joined in one pass, so every byte is copied once.
  Array<NodeRef> joined;
  NodeList raw;
  for (usize i = 0; i < nodes.len;) {
    const Node* n = nodes[i];
    usize end = i + 1;
    if (n->is_text())
      while (end < nodes.len && nodes[end]->is_text() && n->same_markup(nodes[end])) end++;
    if (end - i == 1) {
      raw.push(n);
    } else {
      joined.push(node_joined_text(Slice<const Node* const>(nodes.data + i, end - i)));
      raw.push(joined.last().get());
    }
    i = end;
  }
  return fragment_adopt(build_tree(raw.data, raw.len));
}

Fragment Fragment::from_node(const Node* node) {
  if (!node) return Fragment();
  return fragment_adopt(make_leaf(&node, 1));
}

const Node* Fragment::child(i32 index) const {
  IW_CHECK(root && index >= 0 && (u32)index < root->count);
  if (root->height == 0) return root->items()[index];
  return chunk_at(root, (u32)index);
}

void Fragment::collect(i32 from, i32 to, Array<const Node*>& out) const {
  if (from >= to || !root) return;
  NodeList list;
  collect_chunk(root, (u32)from, (u32)to, list);
  for (const Node* n : list) out.push(n);
}

i32 Fragment::offset_at(i32 index) const {
  if (index >= child_count()) return size();
  return offset_at_chunk(root, (u32)index);
}

IndexOffset Fragment::find_index(i32 pos, i32 round) const {
  if (pos == 0) return {0, 0};
  i32 sz = size();
  if (pos == sz) return {child_count(), pos};
  IW_CHECK(pos > 0 && pos < sz);
  const Chunk* c = root;
  i32 index = 0, offset = 0;
  while (c->height) {
    const Chunk* const* kids = c->kids();
    for (u32 k = 0;; k++) {
      const Chunk* kid = kids[k];
      i32 end = offset + (i32)kid->size;
      if (pos < end) {
        c = kid;
        break;
      }
      if (pos == end) return {index + (i32)kid->count, end};
      offset = end;
      index += (i32)kid->count;
    }
  }
  const Node* const* items = c->items();
  for (u16 i = 0; i < c->width; i++) {
    i32 end = offset + items[i]->node_size();
    if (pos < end) return round <= 0 ? IndexOffset{index + (i32)i, offset} : IndexOffset{index + (i32)i + 1, end};
    if (pos == end) return {index + (i32)i + 1, end};
    offset = end;
  }
  return {index + (i32)c->width, offset};
}

void Fragment::append_text_between(String& out, i32 from, i32 to, Str block_separator, Str leaf_text, bool* first) const {
  if (!root) return;
  nodes_between(from, to, [&](const Node* node, i32 pos, const Node*, i32) -> bool {
    if (node->is_text()) {
      i32 start = from > pos ? from - pos : 0;
      i32 end = to - pos;
      if (end > node->node_size()) end = node->node_size();
      if (end > start) out.append(sub(node->text(), (usize)start, (usize)(end - start)));
      return false;
    }
    if (node->is_leaf()) {
      if (!leaf_text.empty()) {
        if (node->is_block() && !block_separator.empty()) {
          if (!*first) out.append(block_separator);
          *first = false;
        }
        out.append(leaf_text);
      } else if (node->type->to_text) {
        if (node->is_block() && !block_separator.empty()) {
          if (*first) {
            usize before = out.len();
            node->type->to_text(node, out);
            if (out.len() > before) *first = false;
          } else {
            usize before = out.len();
            out.append(block_separator);
            usize after_sep = out.len();
            node->type->to_text(node, out);
            if (out.len() == after_sep) {
              if (before == 0) out.clear();
              else {
                out.buf.len = (u32)(before + 1);
                out.buf[before] = '\0';
              }
            }
          }
        } else {
          node->type->to_text(node, out);
        }
      }
      return false;
    }
    if (node->is_textblock() && !block_separator.empty()) {
      if (!*first) out.append(block_separator);
      *first = false;
    }
    return true;
  });
}

String Fragment::text_between(i32 from, i32 to, Str block_separator, Str leaf_text) const {
  String out;
  bool first = true;
  append_text_between(out, from, to, block_separator, leaf_text, &first);
  return out;
}

i32 Fragment::shared_prefix(const Fragment& other) const {
  return (i32)shared_edge(root, other.root, 1, (u32)min(child_count(), other.child_count()));
}

i32 Fragment::shared_suffix(const Fragment& other, i32 maxn) const {
  return (i32)shared_edge(root, other.root, -1, (u32)min(min(child_count(), other.child_count()), maxn));
}

Fragment Fragment::replace_child(i32 index, const Node* node) const {
  const Node* current = child(index);
  if (current == node) return *this;
  return fragment_adopt(replace_at(root, (u32)index, node));
}

Fragment Fragment::splice(i32 from, i32 to, Slice<const Node* const> nodes) const {
  NodeRef first_joined, last_joined;
  NodeList ins;
  for (const Node* n : nodes) ins.push(n);
  i32 n_children = child_count();
  if (ins.len) {
    const Node* first = ins[0];
    if (first->is_text() && from > 0) {
      const Node* before = child(from - 1);
      if (before->is_text() && before->same_markup(first)) {
        String text(before->text());
        text.append(first->text());
        first_joined = node_with_text(before, text.str());
        ins[0] = first_joined.get();
        from--;
      }
    }
    const Node* last = ins[ins.len - 1];
    if (last->is_text() && to < n_children) {
      const Node* after = child(to);
      if (after->is_text() && after->same_markup(last)) {
        String text(last->text());
        text.append(after->text());
        last_joined = node_with_text(last, text.str());
        ins[ins.len - 1] = last_joined.get();
        to++;
      }
    }
  } else if (from > 0 && to < n_children && from < to) {
    const Node* before = child(from - 1);
    const Node* after = child(to);
    if (before->is_text() && after->is_text() && before->same_markup(after)) {
      String text(before->text());
      text.append(after->text());
      first_joined = node_with_text(before, text.str());
      ins.push(first_joined.get());
      from--;
      to++;
    }
  }
  if (from == to && ins.len == 0) return *this;
  if (!root) return fragment_adopt(build_tree(ins.data, ins.len));
  ChunkList out;
  splice_chunk(root, (u32)from, (u32)to, ins.data, ins.len, out);
  return fragment_adopt(root_from(out));
}

Fragment Fragment::append(const Fragment& other) const {
  if (!other.size()) return *this;
  if (!size()) return other;
  NodeList items;
  collect_chunk(other.root, 0, other.root->count, items);
  return splice(child_count(), child_count(), Slice<const Node* const>(items.data, items.len));
}

Fragment Fragment::add_to_start(const Node* node) const { return splice(0, 0, Slice<const Node* const>(&node, 1)); }

Fragment Fragment::add_to_end(const Node* node) const {
  return splice(child_count(), child_count(), Slice<const Node* const>(&node, 1));
}

Fragment Fragment::slice_children(i32 from, i32 to) const {
  i32 n = child_count();
  if (from <= 0 && to >= n) return *this;
  if (to <= from) return Fragment();
  if (root->height == 0) return fragment_adopt(make_leaf(root->items() + from, (u32)(to - from)));
  Fragment f = *this;
  if (to < n) {
    ChunkList out;
    splice_chunk(f.root, (u32)to, f.root->count, nullptr, 0, out);
    f = fragment_adopt(root_from(out));
  }
  if (from > 0) {
    ChunkList out;
    splice_chunk(f.root, 0, (u32)from, nullptr, 0, out);
    f = fragment_adopt(root_from(out));
  }
  return f;
}

Fragment Fragment::cut(i32 from, i32 to) const {
  i32 sz = size();
  if (to > sz) to = sz;
  if (from <= 0 && to >= sz) return *this;
  if (to <= from) return Fragment();
  IndexOffset sf = find_index(from);
  i32 start_index = sf.index, start_pos = sf.offset;
  IndexOffset ef = find_index(to);
  bool end_inside = ef.offset != to;
  i32 end_index = end_inside ? ef.index + 1 : ef.index;
  i32 end_pos = ef.offset;
  i32 count = end_index - start_index;
  if (count <= kLeafMax || root->height == 0) {
    if (count <= 0) return Fragment();
    NodeList gathered;
    const Node* const* src = nullptr;
    if (root->height == 0) {
      src = root->items() + start_index;
    } else {
      collect_chunk(root, start_index, end_index, gathered);
      src = gathered.data;
    }
    const Node* items[kLeafMax];
    NodeRef kept[2];
    i32 kept_n = 0;
    i32 pos = start_pos;
    for (i32 i = 0; i < count; i++) {
      const Node* c = src[i];
      i32 csize = c->node_size();
      i32 cend = pos + csize;
      if (pos < from || cend > to) {
        NodeRef cut_node;
        if (c->is_text()) {
          i32 s = from > pos ? from - pos : 0;
          i32 e = to < cend ? to - pos : csize;
          cut_node = c->cut(s, e);
        } else {
          i32 inner_from = from > pos + 1 ? from - pos - 1 : 0;
          i32 inner_to = to < cend - 1 ? to - pos - 1 : c->content_size();
          cut_node = c->cut(inner_from, inner_to);
        }
        items[i] = cut_node.get();
        kept[kept_n++] = move(cut_node);
      } else {
        items[i] = c;
      }
      pos = cend;
    }
    return fragment_adopt(make_leaf(items, count));
  }
  // Large range in a B-tree: share the untouched middle, only the two edge children are cut.
  Fragment frag = slice_children(start_index, end_index);
  if (start_pos < from) {
    const Node* first = frag.child(0);
    NodeRef cutn = first->is_text() ? first->cut(from - start_pos) : first->cut(from - start_pos - 1);
    frag = frag.replace_child(0, cutn.get());
  }
  if (end_inside) {
    i32 last_index = frag.child_count() - 1;
    const Node* last = frag.child(last_index);
    NodeRef cutn = last->is_text() ? last->cut(0, to - end_pos) : last->cut(0, to - end_pos - 1);
    frag = frag.replace_child(last_index, cutn.get());
  }
  return frag;
}

bool Fragment::eq(const Fragment& other) const {
  if (root == other.root) return true;
  if (child_count() != other.child_count() || size() != other.size()) return false;
  NodeList a, b;
  collect_chunk(root, 0, root->count, a);
  collect_chunk(other.root, 0, other.root->count, b);
  for (u32 i = 0; i < a.len; i++)
    if (!a[i]->eq(b[i])) return false;
  return true;
}

void Fragment::append_string(String& out) const {
  bool first = true;
  for_each([&](const Node* n, i32, i32) {
    if (!first) out.append(", ");
    first = false;
    n->append_string(out);
  });
}

}  // namespace iw::model
