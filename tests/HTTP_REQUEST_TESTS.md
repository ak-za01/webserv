# Chunk ending and trailer edge tests

Run from the repository root:

```sh
make test-parser
```

For AddressSanitizer and UndefinedBehaviorSanitizer checks:

```sh
make test-parser-sanitize
```

Both targets build the test executable when its sources or parser header change,
then run it. Failed checks return a nonzero exit code. `make clean` removes both
test executables. The default server build does not use sanitizer flags.

## Coverage and results

2026-11-14: 1,027,786 checks, zero failures in both normal and sanitizer runs.
No AddressSanitizer or UndefinedBehaviorSanitizer diagnostics. The project build
also passes. `main.cpp` now contains response demonstrations; parser assertions
remain in `tests/http_chunk_edges.cpp`.

- Content-Length duplicate/comma-separated values, conflicting values, decimal
  overflow, exact/zero body limits, and all 256 byte values in a binary body.
  Valid and invalid cases are exercised across every two-part receive split.
- Missing/duplicate/invalid Host, malformed methods/targets/headers, custom
  method tokens, query extraction, bracketed hosts/ports, case normalization,
  OWS trimming, and duplicate generic headers. Unsupported/malformed transfer
  encodings and Transfer-Encoding plus Content-Length are rejected.
- Reset from every parser state clears all request fields and preserves both
  the caller's buffer and configured body-size limit. A stream of 1,000 mixed
  GET, POST (both framing modes), and DELETE requests stays correctly ordered
  across random receive boundaries.
- All 65,536 two-byte trailer lines, with empty/nonempty bodies and whole/split
  delivery: 262,144 parser runs. Valid field lines are discarded; malformed
  lines produce 400; the empty line completes the request.
- Valid and malformed trailers across every two-part receive split, with or
  without a Trailer header. Includes duplicate fields, folded lines, invalid
  field names, control bytes, and incorrect line endings.
- A 1 MiB trailer and 10,000 trailer fields are consumed without storing them.
  Discarded Host, Content-Length, and Transfer-Encoding fields do not change
  the original headers, body framing, or extracted host.
- Binary bodies containing fake zero chunks, trailer fields, NUL, and request
  text. Body contents and pipeline remainders must match exactly.
- Truncated chunk framing and trailer lines wait for more input. No completion
  before the final empty line. Bytes after it belong to subsequent input.
- Invalid/overflowing chunk sizes, body-limit errors, and Content-Length framing.
- 20,000 deterministic fragmented requests, alternating empty trailer sections,
  valid trailers, and malformed trailers, with reset after success/error.
- Version validation accepts HTTP/1.1, returns 505 for unsupported versions
  such as HTTP/1.0 and HTTP/2.0, and returns 400 for malformed/empty versions.
  The tests distinguish these outcomes.

These are direct parser tests, not network/server resilience tests. The connection
layer must handle timeouts/EOF on incomplete framing and handle parsing errors
without treating rejected bytes as a new request. Trailer fields receive basic
syntax validation only; they are never stored or merged into the original headers.

## Subject and protocol context

Source: /Users/anwar/42_projects/CC_projects/M_5/webserv/webserv.pdf

The supplied subject does not explicitly mention trailers. Printed page 7 says
full RFC implementation is unnecessary; printed page 11 requires un-chunking
requests before CGI. The parser nevertheless consumes valid trailer fields to
preserve message boundaries, discarding metadata it does not use.

RFC 7230 sections 4.1.2 and 4.1.3 describe trailer fields and reading through the
final empty line. RFC 9112 section 7.1.2 explicitly permits discarding fields:
https://www.rfc-editor.org/rfc/rfc7230.html#section-4.1.2
https://www.rfc-editor.org/rfc/rfc9112.html#section-7.1.2
