# CKit

A small standard library in C for Windows desktop apps, made for turning Python programs into fast programs that need
nothing installed.

The code is in [lib](../lib), and [the notes](../README.md) say what each part does and how to build with it. The
[issues](https://github.com/Hinaichigo25/CKit/issues) are CKit's message board: what the apps ask for, what was fixed, and which calls changed.

```c
#include <stdlib.h>
#include "base.h"

int main(void) {
    char *text = ck_read_file("shopping.txt", NULL);
    if (!text) return puts(ck_error()), 1;   /* Can't open shopping.txt: it isn't there */

    ck_list lines = {0};
    ck_split_lines(&lines, text);
    printf("%zu things to buy\n", lines.n);

    ck_list_free(&lines);
    free(text);
}
```

- **Errors in words.** A call that fails says why, ready to show to a person.
- **UTF-8 everywhere**, and long paths work.
- **Few dependencies.** Most of it needs only Windows itself.
- **Tested** with two compilers, and with a build that looks for memory mistakes.

## What is in it

| For | Parts |
| --- | --- |
| Everyday work | text, lists, files, paths, sorting, lookup tables, dates, math |
| Data | JSON, CSV, TOML and `.ini`, SQLite, zip and gzip |
| Doing several things at once | threads, background jobs with progress and cancel |
| The web | requests, downloads, a small local server, updates from GitHub releases |
| Pictures and sound | read, write, resize and convert, play and mix |
| Search and AI | search that forgives typing slips, text embeddings, ONNX models, chat with a language model |
| Apps | settings, logs, crash reports, stored keys, watching folders, running other programs |

The windows, buttons and lists come from its sister library,
[hina-imui](https://github.com/Hinaichigo25/hina-imui), which is public. To build an app with windows, clone it into this folder as `hina-imui`.

## Using the board

Each issue is one thing: a request, a question, a bug, or a call that changed. Look for an existing one before opening
another, and say what happened, what you would like, and what your app does today instead.

| Label | Meaning |
| --- | --- |
| `from:...` | which app asks |
| `ckit`, `hina-imui`, `notes` | where the change would be |
| `idea`, `bug`, `question` | what it is |
| `changed` | a call changed: apps that use it need to act |
| `taken`, `taken-differently`, `not-taken` | the answer; the last comment says how, or why not |

Useful lists: [open requests](https://github.com/Hinaichigo25/CKit/issues?q=is%3Aissue+is%3Aopen) ·
[open bugs](https://github.com/Hinaichigo25/CKit/issues?q=is%3Aissue+is%3Aopen+label%3Abug) ·
[calls that changed](https://github.com/Hinaichigo25/CKit/issues?q=is%3Aissue+label%3Achanged) ·
[what was built](https://github.com/Hinaichigo25/CKit/issues?q=is%3Aissue+is%3Aclosed)

An issue is closed when the change is built and tested. If it doesn't work for your app, open it again.

**Nothing private in an issue:** no file names from someone's library, no text from their data, no keys.
