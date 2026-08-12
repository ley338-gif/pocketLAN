# LLDP parser unit tests (host-testable, no ESP-IDF required)

This test binary exercises `components/lldp` in isolation. It has zero
ESP-IDF dependency by design (see `docs/LLDP.md`), so it can and should be
run in normal desktop CI, not only on-target.

## Status of this test in the current session

**Written, but not compiled or executed in this environment.** The machine
this project was authored on has no C compiler (`gcc`/`clang`/`cl.exe`), no
Python, and no ESP-IDF installation available (`idf.py` not found, verified
2026-08-10). See `docs/TEST_PLAN.md` for the exact verification status of
every part of this project — nothing here is claimed as "passing" until
someone with a working toolchain actually runs it.

## Build & run

Requires only a C99 compiler. From the repository root:

```bash
gcc -std=c99 -Wall -Wextra -Wpedantic \
    -Icomponents/lldp/include \
    test/lldp_parser/test_lldp_parser.c \
    components/lldp/lldp_tlv.c \
    components/lldp/lldp_parse.c \
    components/lldp/lldp_format.c \
    -o /tmp/test_lldp_parser
/tmp/test_lldp_parser
```

On Windows with MSVC (`cl.exe`), from a Developer Command Prompt:

```powershell
cl /std:c11 /I components\lldp\include ^
   test\lldp_parser\test_lldp_parser.c ^
   components\lldp\lldp_tlv.c components\lldp\lldp_parse.c components\lldp\lldp_format.c ^
   /Fe:test_lldp_parser.exe
.\test_lldp_parser.exe
```

(MSVC has no C99 mode; `/std:c11` is used instead. The parser and test file
avoid VLAs and C99-only syntax beyond mixed declarations and compound
literals, both of which MSVC's C11 mode accepts.)

For extra confidence once a toolchain is available, run under a memory
sanitizer, which is what actually proves the bounds-checking claims in
`components/lldp`:

```bash
gcc -std=c99 -Wall -Wextra -fsanitize=address,undefined -g \
    -Icomponents/lldp/include \
    test/lldp_parser/test_lldp_parser.c \
    components/lldp/lldp_tlv.c components/lldp/lldp_parse.c components/lldp/lldp_format.c \
    -o /tmp/test_lldp_parser_asan
/tmp/test_lldp_parser_asan
```

## What it covers

The 12 cases required by the task brief (see file comments for the mapping):
minimal valid packet, Chassis ID, Port ID, System Name, Port Description,
Management Address, PVID, unknown TLV, truncated TLV, wrong length,
missing End-TLV, multiple Organizationally-Specific TLVs — plus three bonus
fuzz-style cases (NULL/empty input, all-zero/all-0xFF buffers, and a small
deterministic pseudo-random fuzz loop).
