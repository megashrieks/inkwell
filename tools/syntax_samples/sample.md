# Inkwell

A native, plugin-based **rich text editor** with its own *GPU renderer*.

## Getting started

1. Install the [LLVM toolchain](https://llvm.org/) and Visual Studio.
2. Run `build.bat release` from the repository root.
3. Open `build\release\spike.exe`.

- Fast startup
- **Zero** idle CPU
  - nested item with `code`
* another bullet

> Note: the editor is not ready yet.
> It is being built in the open.

### Code

```ts
const editor = createEditor({ plugins: [history(), lists()] })
editor.focus()
```

```
plain fenced block
```

    indented code block

| Option | Default |
| ------ | ------- |
| `wrap` | `false` |

---

Some __strong__ and _emphasis_ text, ~~struck~~ text, an ![image](logo.png "Logo") and a footnote[^1].

[^1]: The footnote text.
