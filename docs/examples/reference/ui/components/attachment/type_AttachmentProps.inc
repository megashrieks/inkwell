#include "ui/components/attachment.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return Attachment(AttachmentProps{.name = "notes.txt"});
}
