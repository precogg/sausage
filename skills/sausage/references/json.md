# Machine-First JSON & Exit Codes

Pass --json to any verb for a single JSON document on stdout.
Exit codes:
  0   success
  1   game, check, or test failure
  2   invalid CLI usage or manifest
  3   missing or drifted toolchain dependency
  4   runtime crash or timeout
  101 Blood runtime trap

`sausage run` and `sausage x` return the game's or the tool's own code, or 128 + N when signal N ended it. Once it starts, stdout is its own.
