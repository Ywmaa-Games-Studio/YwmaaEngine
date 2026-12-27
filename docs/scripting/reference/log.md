# Messages

Write to the console.

```c
#include "core/logger.h"
```

### E_LOG_LEVEL

```c
typedef enum E_LOG_LEVEL {
    LOG_LEVEL_ERROR = 0,
    LOG_LEVEL_WARNING = 1,
    LOG_LEVEL_INFO = 2,
    LOG_LEVEL_DEBUG = 3,
    LOG_LEVEL_TRACE = 4
} E_LOG_LEVEL;
```

### PRINT_ERROR

```c
PRINT_ERROR(...)
```

Logs an error-level message.

### PRINT_WARNING

```c
PRINT_WARNING(...)
```

Logs a warning-level message.

### PRINT_INFO

```c
PRINT_INFO(...)
```

Logs a info-level message.

### PRINT_DEBUG

```c
PRINT_DEBUG(...)
```

Logs a debug-level message.

### PRINT_TRACE

```c
PRINT_TRACE(...)
```

Logs a trace-level message. Should be used for verbose debugging purposes.

- `message`: The message to be logged.
- `...`: Any formatted data that should be included in the log entry.
