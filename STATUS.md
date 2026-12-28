undefined

### CI121 window startup correction
Server2025 compiled, but all UI entry points lacked visible top-level window and runtime intent restoration failed. Exact source defect: accidental literal backslash-n after line comment swallowed ShowWindow and restore timer. Restored actual newline; no test changes, intended explicit --tray path remains hidden and ordinary launch shown. #31 still passed. Re-run both Windows matrices and inspect actual caption/ASUS/tray evidence; physical PC not tested.
