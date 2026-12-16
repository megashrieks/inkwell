// bench_cascade_dir_auto: a dir="auto" box over 1 MB of text in 4096 text elements, whose last
// text changes every iteration (between two words of the same direction, so nothing restyles):
// the cost of finding the box's direction again. Neutral: every text before the last has no
// strong character (digits, punctuation, Arabic-Indic digits, bullets), so the whole MB is read,
// the worst case. Mixed: Latin and Hebrew words, read up to the first letter.
#include "harness.h"
#include "scenes.h"

using namespace iw;
using namespace iw::bench;

static constexpr u32 kDirAutoTexts = 4096, kDirAutoBytes = 256;

static void dir_auto_case(Bench& b, bool neutral) {
  // ASCII digits and punctuation, U+0661 (Arabic-Indic one, AN) and U+2022 (bullet, ON).
  static const char kNeutral[] = "12, 3.4 (5) \xD9\xA1\xD9\xA1 \xE2\x80\xA2 ";
  static const char kMixed[] = "Hello \xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D world ";
  static const char kWordA[] = "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D", kWordB[] = "\xD7\xA2\xD7\x95\xD7\x9C\xD7\x9D";
  Str unit = neutral ? Str(kNeutral) : Str(kMixed);
  usize total = (usize)kDirAutoTexts * kDirAutoBytes;
  char* text = (char*)heap_alloc(total);
  for (usize i = 0; i < total; i++) text[i] = unit[(i % kDirAutoBytes) % unit.len()];
  // Whole units per element, so no element ends inside a UTF-8 sequence.
  usize per = kDirAutoBytes - kDirAutoBytes % unit.len();
  Document* doc = heap_new<Document>();
  Element* root = heap_new<Element>();
  Element* box = heap_new<Element>();
  Element* texts[kDirAutoTexts];
  doc->root = root;
  append_child(root, box);
  Attr dir{"dir", "auto"};
  box->set_attrs({&dir, 1});
  for (u32 i = 0; i < kDirAutoTexts; i++) {
    texts[i] = heap_new<Element>();
    texts[i]->tag = Tag::Text;
    texts[i]->text = Str(text + (usize)i * kDirAutoBytes, per);
    append_child(box, texts[i]);
  }
  Element* last = texts[kDirAutoTexts - 1];
  last->text = kWordA;
  resolve_styles(doc);
  clear_dirty(root);
  IW_CHECK(box->style->text.direction == text::Direction::Rtl || !neutral);
  b.metric("text_bytes", (f64)per * (kDirAutoTexts - 1));
  bool flip = false;
  b.run([&] {
    flip = !flip;
    last->text = flip ? Str(kWordB) : Str(kWordA);
    mark_dirty(last, DirtyStyle | DirtyLayout | DirtyPaint);  // style: Document::style_dir_auto
    ResolveStats st;
    resolve_styles(doc, {}, &st);
    clear_dirty(root);
    b.count("resolved", st.resolved);
  });
  IW_CHECK(box->style->text.direction == (neutral ? text::Direction::Rtl : text::Direction::Ltr));
  for (Element* e : texts) style_release(e);
  style_release(box);
  style_release(root);
  for (Element* e : texts) heap_delete(e);
  heap_delete(box);
  heap_delete(root);
  heap_delete(doc);
  heap_free(text);
}

BENCH(cascade_dir_auto_neutral_1mb) { dir_auto_case(b, true); }
BENCH(cascade_dir_auto_mixed_1mb) { dir_auto_case(b, false); }

// Implementation files last (unity build).
#include "unity_ui.inc"
