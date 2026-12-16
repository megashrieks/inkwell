// One warm row alternating between two known class strings. Count full rule
// matches independently of time, and verify both transitions change the style.
#include "harness.h"
#include "scenes.h"

using namespace iw;
using namespace iw::bench;

BENCH(class_alternating) {
  Document doc;
  Element root, row;
  doc.root = &root;
  append_child(&root, &row);
  bool wide = false;
  row.classes = "p-2";
  resolve_styles(&doc);
  b.run([&] {
    wide = !wide;
    row.classes = wide ? Str("p-4") : Str("p-2");
    mark_dirty(&row, DirtyStyle);
    ResolveStats st;
    resolve_styles(&doc, {}, &st);
    clear_dirty(&root);
    IW_CHECK(st.changed == 1 && row.style->layout.padding[SideLeft].px == (wide ? 16 : 8));
    b.count("resolutions", st.resolved);
  });
  style_release(&row);
  style_release(&root);
}

#include "unity_ui.inc"
