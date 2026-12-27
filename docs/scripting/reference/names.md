# Names

`yname`: texts that are compared often, as numbers.

```c
#include "core/yname.h"
```

### yname

```c
typedef u64 yname;
```

A name as a number, for names that are compared often: nodes, bones, parts of an asset, shader parameters.

It is a hash of the text, so the same text has the same number on every thread, in every run and on every platform. Upper and lower case differ. The text is kept, and can be asked for with [`yname_string`](#yname_string). Assets are referred to by `ASSET_ID` (`core/uuid.h`), which stays the same when they are renamed.

### YNAME_NONE

```c
#define YNAME_NONE 0
```

The name of no text and of the empty text.

### yname_create

```c
yname yname_create(const char* text);
```

The name for a text, which is kept if it is new. Only new texts can allocate.

**Returns:** [`YNAME_NONE`](#yname_none) for no or empty text, and with an error in the log if another text has the same number.

### yname_hash

```c
yname yname_hash(const char* text);
```

The number that [`yname_create`](#yname_create) gives a text, without keeping the text or taking a lock.

### yname_string

```c
const char* yname_string(yname name);
```

The text of a name, "" if it isn't known. It stays valid until the engine shuts down.
