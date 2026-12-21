# Style Guide

- C99 with GNU extensions (`-std=gnu99`).

- Function declarations hold linkage variables.
- Suckless style function definition:
```c
void
Function(...)
{
}
```

- Macros: SNAKE_CASE
- Structs and types: snake_case
- Functions: PascalCase

- Header files are laid out in this order:
  1. Guard (`#pragma once`), then includes
  2. Macros
  3. Types
  4. Function declarations
