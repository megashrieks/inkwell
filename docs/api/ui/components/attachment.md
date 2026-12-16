# `ui/components/attachment.h`

An attachment is a file that goes along with a message, like the photo in an
email. `Attachment` shows one: a small box with a border around the file's
name, and before the name, a small picture of the file if you have one. It
only shows the file. What a click on it does, like opening the file, is up to
the code around it.

```cpp
struct AttachmentProps {
  Str name;
  Str preview_src = {};
};
```

The file to show:

| Field | What it does | Default |
|---|---|---|
| `name` | The name to show, like `"notes.txt"`. It must not be empty | none |
| `preview_src` | A small picture of the file, shown before its name: the path of a PNG or JPEG file, like `"C:/photos/cat.jpg"`, or the name of an image in memory, as the [images page](../images.md) explains | none, so no picture |

```cpp
inline Node* Attachment(const AttachmentProps& p);
```

Builds the attachment and returns its node. Call it yourself, as the example
does, and not through `component`. It copies the name and the path before it
returns, so they may come from a `String` that your function is about to
throw away. Through `component`, it would run later, after such a `String` is gone.

The name is 14 px and medium weight. With a `preview_src`, a 48 px square
comes first, 8 px before the name. The picture is made as large as fits in
the square without being cut: a picture twice as wide as it is tall is 48 by
24 px. Behind it is a soft fill, which shows around it, while it loads, and
for good if it cannot load. A screen reader reads the name and skips the
picture.

The box is never wider than the space around it. A long name wraps onto more
lines, and breaks inside a word when one word is longer than a line, like
`quarterly-report-final-version-2.pdf` in a narrow column.

In a debug build, an empty `name` stops the program with the message
`Attachment: name is empty; provide a display name`.

Example (`type_AttachmentProps.inc`):

```cpp
#include "ui/components/attachment.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return Attachment(AttachmentProps{.name = "notes.txt"});
}
```

An attachment with a name and no picture: a box with a thin border around
the words notes.txt. The box is only as wide as the name, plus 12 px of space
on each side.
