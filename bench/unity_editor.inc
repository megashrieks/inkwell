// The native editor (src/editor: headers over the model and the UI) for bench executables (unity
// build): the model with its formats, the virtual list of the view's rows, then the UI stack with
// the harness and base. Include it last.
#define IW_BENCH_UNITY_EDITOR 1
#include "unity_model.inc"
#include "ui/virtual_list.cpp"
#include "unity_ui.inc"
