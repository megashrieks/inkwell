#include "base/hash.h"

using namespace iw;

void example(HashMap<u32, Str>& self) {
  self.set(1, "alpha");
  self.set(2, "beta");
  if (Str* name = self.find(1)) log_info("%.*s", (int)name->len(), name->ptr);
  self.clear();
}
