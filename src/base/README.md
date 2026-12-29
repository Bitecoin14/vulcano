# src/base: small helpers

Used by almost everything, and knows nothing about CAD.

| File | What is in it |
|---|---|
| [error.hpp](error.hpp) | `Error`: the only kind of exception for problems the user should read |
| [expression.hpp](expression.hpp), [expression.cpp](expression.cpp) | Values with units, such as `"2 * width + 5 mm"`. `evaluate()` calculates them, `to_length()` and others check the unit |
| [text.hpp](text.hpp), [text.cpp](text.cpp) | Texts for messages: `did_you_mean()` finds the closest name, `listed()` writes "a, b and c" |
| [files.hpp](files.hpp), [files.cpp](files.cpp) | `read_file()`, and `write_safely()`, which never leaves a half-written file. File names in UTF-8 |
| [base64.hpp](base64.hpp), [base64.cpp](base64.cpp) | Any bytes as text, for files inside JSON |
| [process.hpp](process.hpp), [process.cpp](process.cpp) | `run_process()` starts another program with limits for time and memory. Also: how much memory this program uses |

## Good to know

- An expression is read by a small hand-written parser. The order of its functions is the order of the operations: `sum()` calls `product()`,
  which calls `sign()`, `power()` and `atom()`.
- A `Quantity` counts the powers of length and angle. So `5 mm * 5 mm` is an area, and adding it to a length is refused.
- `process.cpp` has one half for Windows and one for Linux. Windows limits the program from outside, with a job object. On Linux the
  program limits itself in `be_a_worker()`.
- Tests: `tests/expression_test.cpp`, and for files `tests/files_test.cpp`.
