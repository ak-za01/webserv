# HTTP tests

The default test target now checks response generation:

```sh
make test
make test-sanitize
```

The previous request-parser suite is retained separately:

```sh
make test-parser
make test-parser-sanitize
```

All builds use `-Wall -Wextra -Werror -std=c++98`. Targets rebuild when their
source files or relevant header change. Sanitizer flags apply only to test
executables. `make clean` removes all four test executables.

## Response tests

Source: [http_response_test.cpp](http_response_test.cpp).
Current flow and detailed findings:
[HTTP_RESPONSE_GENERATION.md](../docs/HTTP_RESPONSE_GENERATION.md).

The suite uses an independent wire-format checker, not the request parser.
It covers every supported status, project fallback behavior, inline and file
body modes, 204, binary and UTF-8 payloads, 2 MiB bodies, header casing and
control bytes, Content-Length/Transfer-Encoding conflicts, changed numeric
locale, repeated builds, 20,000 deterministic generated responses (seed 0x7230),
and 1,000 concatenated responses.

On 2026-11-14, both response runs completed **22,620 checks with zero failures**.
All 237 previous failures pass after the builder's framing, header-validation,
and numeric-formatting fixes; test expectations were not weakened.
Tests return nonzero on failure. Output limits each
group to its first eight failure messages and counts the rest; no failures are
ignored or marked expected. No sanitizer diagnostics were reported.

The tests initialize every HttpResponse field. They do not exercise undefined
uninitialized member reads, real socket writes, actual file streaming, HEAD,
CONNECT, or unsupported response encodings/status behavior beyond the existing
500 fallback. Invalid-input checks accept refusal or safe omission/normalization;
they require that the builder never return malformed framing for those cases.

## Request tests

See [HTTP_REQUEST_TESTS.md](HTTP_REQUEST_TESTS.md). The retained parser suite
passed **1,027,786 checks with zero failures** in both normal and sanitizer runs
on 2026-11-14, with no sanitizer diagnostics.
